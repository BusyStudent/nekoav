#include <nekoav/elements/queue.hpp>
#include <nekoav/message.hpp>
#include <nekoav/error.hpp>
#include <ilias/task.hpp>
#include <ilias/sync.hpp>
#include <algorithm>
#include <deque>
#include "log.hpp"

namespace nekoav {

using namespace std::chrono_literals;

struct Queue::Impl {
    // Data
    std::deque<std::variant<Sample, Event> > queue;
    size_t   queueCapacity = 100; // Maximum capacity
    size_t   samplesCount = 0; // The number of samples in the queue
    Duration samplesDuration; // The duration of the samples in the queue

    // Buffering controls
    BufferingPolicy policy = BufferingPolicy::Duration{2s};

    // Sync
    ilias::Event queueHasSpace {ilias::Event::AutoClear};
    ilias::Event queueHasItem;
    ilias::Event pauseRequested;

    ilias::WaitHandle<void> pullWorker;

    // Queue utils, for ensure the queue state
    auto queueClear() -> void {
        samplesCount = 0;
        samplesDuration = 0ms;
        queue.clear();
    }
};

Queue::Queue(std::string_view name) : 
    Transform(name),
    d(std::make_unique<Impl>()),
    mInput(createInputPad("in")),
    mOutput(createOutputPad("out"))
{
    // Set capacity
    mInput.mutableCaps().insertOrAssign(Caps::Any, Value::Any{});
    mOutput.mutableCaps().insertOrAssign(Caps::Any, Value::Any{});

    // Bind it
    mInput.setPushCallback<&Queue::onPadPush>(this);
    mInput.setEventCallback<&Queue::onPadEvent>(this);
}

Queue::~Queue() {
    assert(!d->pullWorker); // Must be waited
}

auto Queue::setCapacity(size_t capacity) -> void {
    d->queueCapacity = capacity;
}

auto Queue::capacity() const -> size_t {
    return d->queueCapacity;
}

auto Queue::onRun() -> IoTask<void> {
    assert(!d->pullWorker); // Must be waited or not started
    d->pauseRequested.clear();
    d->pullWorker = ilias::spawn(doPull());
    co_return {};
}

auto Queue::onPause() -> IoTask<void> {
    d->pauseRequested.set();
    co_await std::exchange(d->pullWorker, {});
    co_return {};
}

auto Queue::onPadPush(Pad &, Sample sample) -> IoTask<void> {
    while (d->queue.size() >= d->queueCapacity) { // Wait for space
        co_await d->queueHasSpace;
    }
    // Add the state
    d->samplesCount += 1;
    d->samplesDuration += sample.duration().value_or(0ms);

    // Push it
    d->queue.emplace_back(std::move(sample));
    d->queueHasItem.set();
    co_return {};
}

auto Queue::onPadEvent(Pad &, Event event) -> IoTask<void> {
    if (event.isFlushBegin()) {
        NEKOAV_INFO("[Queue] '{}' flush begin", name());
        d->queueClear();
    }
    if (event.isFlushEnd()) {
        NEKOAV_INFO("[Queue] '{}' flush end", name());
        d->queueHasSpace.set();
    }
    // Forward the event
    if (event.isSerialzed()) { // The event is serialized, push it to the queue
        while (d->queue.size() >= d->queueCapacity) { // Wait for space
            co_await d->queueHasSpace;
        }
        d->queue.emplace_back(std::move(event));
        d->queueHasItem.set();
        NEKOAV_INFO("[Queue] '{}' pushed event to the queue", name());
        co_return {};
    }
    else {
        co_return co_await mOutput.pushEvent(event); 
    }
}

auto Queue::onStop() -> IoTask<void> {
    d->queueClear();
    d->queueHasSpace.set();
    co_return {};
}

auto Queue::doPull() -> Task<void> {
    // Mark the queue name
    co_await ilias::this_coro::setName(name());
    
    while (true) {
        if (d->pauseRequested.isSet()) {
            break;
        }
        while (d->queue.empty()) { // Wait for sample
            d->queueHasItem.clear();
            auto [_, pause] = co_await ilias::whenAny(d->queueHasItem.wait(), d->pauseRequested.wait());
            if (pause) { // The queue is paused or something, return immediately
                NEKOAV_INFO("[Queue] '{}' paused got, pull worker quiting", name());
                co_return;
            }
        }
        auto item = std::move(d->queue.front());
        d->queue.pop_front();
        d->queueHasSpace.set();

        // Push it to the pad
        if (auto sample = std::get_if<Sample>(&item); sample) {
            assert(d->samplesCount != 0);
            // Manage the state...
            d->samplesCount -= 1;
            d->samplesDuration -= sample->duration().value_or(0ms);
            d->samplesDuration = std::max(d->samplesDuration, Duration{0ms}); // Duration can't < 0

            // NEKOAV_INFO("[Queue] '{}', count {}, duration {}", name(), d->samplesCount, d->samplesDuration);

            if (auto res = co_await mOutput.push(std::move(*sample)); !res && res != Err(Error::Flushing)) {
                NEKOAV_INFO("[Queue] '{}' failed to push sample to the pad => {}", name(), res.error().message());
                setErrorState(res.error());
                co_return;
            }
        }
        else {
            auto &event = std::get<Event>(item);
            if (auto res = co_await mOutput.pushEvent(event); !res && res != Err(Error::Flushing)) {
                NEKOAV_INFO("[Queue] '{}' failed to push event to the pad => {}", name(), res.error().message());
                setErrorState(res.error());
                co_return;
            }
        }
    }
}

} // namespace nekoav