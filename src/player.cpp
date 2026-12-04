#include <nekoav/elements/pipeline.hpp>
#include <nekoav/elements/playbin.hpp>
#include <nekoav/player.hpp>

#include <ilias/sync/event.hpp>
#include <ilias/task.hpp>
#include <atomic>
#include "log.hpp"

// TODO: Multithreading and error handling

namespace nekoav {

namespace {

// Cmds
using PlayerCmd = std::variant<
    State,       // Change to new state
    Timestamp,   // Seek to new position
    std::string, // Set new URL
    std::shared_ptr<VideoRenderer> // Set new renderer
>;

} // namespace

struct Player::Impl {
    Pipeline::Ptr pipeline;
    PlayBin::Ptr playbin;
    
    // Runtime State
    std::atomic<State> state{State::Null};
    ilias::Event stateChanged{ilias::Event::AutoClear}; // Maybe we need add watch channel in ilias

    // Sync helper
    ilias::WaitHandle<void> worker;
    ilias::mpsc::Sender<PlayerCmd> cmdSender;

    auto cmdWorker(ilias::mpsc::Receiver<PlayerCmd> cmdReceiver) -> Task<void>;
};

Player::Player(Policy p) : d(std::make_unique<Impl>()) {
    // Prepare the elements
    d->pipeline = std::make_shared<Pipeline>();
    d->playbin = std::make_shared<PlayBin>();
    d->pipeline->addElement(d->playbin);

    // Create unbound channel and start to work
    auto [sender, receiver] = ilias::mpsc::channel<PlayerCmd>();
    d->cmdSender = std::move(sender);
    d->worker = ilias::spawn(
        ilias::finally(d->cmdWorker(std::move(receiver)), d->pipeline->setState(State::Null))
    );
}

Player::Player(Player &&)  = default;

Player::~Player() {
    if (!d || !d->worker) {
        return;
    }

    // Spawn a cleanup worker
    ilias::spawn([d = std::move(d)]() -> Task<void> {
        d->worker.stop();
        co_await std::move(d->worker);
    });
}

auto Player::shutdown() -> Task<void> {
    if (!d || !d->worker) {
        co_return;
    }
    d->worker.stop();
    co_await std::exchange(d->worker, {});
}

auto Player::play() -> void {
    auto _ = d->cmdSender.trySend(State::Running);
}

auto Player::pause() -> void {
    auto _ = d->cmdSender.trySend(State::Paused);
}

auto Player::stop() -> void {
    auto _ = d->cmdSender.trySend(State::Null);
}

auto Player::seek(Timestamp timestamp) -> void {
    auto _ = d->cmdSender.trySend(timestamp);
}

auto Player::state() const -> State {
    return d->state.load();
}

auto Player::position() const -> std::optional<Timestamp> {
    return d->pipeline->position();
}

auto Player::messages() const -> Generator<Message> {
    return d->pipeline->messages();
}

auto Player::positionChanged() const -> Generator<std::optional<Timestamp>> {
    using namespace std::literals;
    while (true) {
        co_await ilias::sleep(500ms);
        co_yield d->pipeline->position();
    }
}

auto Player::stateChanged() const -> Generator<State> {
    while (true) {
        co_await d->stateChanged.wait();
        co_yield d->state.load();
    }
}

auto Player::setUrl(std::string_view url) -> void {
    auto _ = d->cmdSender.trySend(std::string{url});
}

auto Player::setRenderer(std::shared_ptr<VideoRenderer> renderer) -> void {
    auto _ = d->cmdSender.trySend(renderer);
}

auto Player::Impl::cmdWorker(ilias::mpsc::Receiver<PlayerCmd> cmdReceiver) -> Task<void> {
    while (auto cmdOption = co_await cmdReceiver.recv()) {
        auto &cmd = *cmdOption;
        
        // Set state
        if (auto state = std::get_if<State>(&cmd)) {
            NEKOAV_INFO("[Player] set state to {}", *state);
            auto _ = co_await ilias::unstoppable(pipeline->setState(*state));
            this->state.store(*state);
            this->stateChanged.set();
        }
        else if (auto url = std::get_if<std::string>(&cmd)) {
            auto cur = playbin->state();
            auto _ = co_await ilias::unstoppable(pipeline->setState(State::Null));

            NEKOAV_INFO("[Player] set url to {}", *url);
            playbin->setUrl(*url);
            _ = co_await ilias::unstoppable(pipeline->setState(cur));
        }
        else if (auto renderer = std::get_if<std::shared_ptr<VideoRenderer>>(&cmd)) {
            playbin->setRenderer(*renderer);
        }
        else if (auto timestamp = std::get_if<Timestamp>(&cmd)) {
            NEKOAV_INFO("[Player] seek to {}", *timestamp);
            auto _ = co_await ilias::unstoppable(pipeline->sendEvent(SeekEvent {
                .timestamp = *timestamp
            }));
        }
        else {
            // TODO :
            std::abort();
        }
    }
}

} // namespace nekoav