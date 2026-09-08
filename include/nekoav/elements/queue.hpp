#pragma once

#include <nekoav/element.hpp>
#include <nekoav/sample.hpp>
#include <optional>
#include <variant>

namespace nekoav {

// TODO: Impl this
/**
 * @brief The policy of the buffering
 * 
 */
class BufferingPolicy {
public:
    using Duration = nekoav::Duration; // Limit by time
    using Items    = std::size_t;      // Limit by samples count
    using Storage  = std::variant<Duration, Items>;

    BufferingPolicy(const BufferingPolicy &) = default;
    BufferingPolicy(BufferingPolicy &&) = default;
    BufferingPolicy() = delete; // Must specify event type

    // Direct construct inner
    template <typename T> requires (std::is_constructible_v<Storage, T>)
    BufferingPolicy(T &&event) : mStorage(std::forward<T>(event)) {}
private:
    Storage mStorage;
};

/**
 * @brief The queue, it will receive the data from in pads and push it to the out pad
 * 
 */
class NEKOAV_API Queue final : public Transform {
public:
    Queue(std::string_view name = {});
    ~Queue();

    // Buffering controls
    auto setPolicy(BufferingPolicy policy) -> void;
    auto policy() const -> BufferingPolicy;

    // Capacity
    auto setCapacity(size_t capacity) -> void;
    auto capacity() const -> size_t;
private:
    auto onRun() -> IoTask<void> override;
    auto onPause() -> IoTask<void> override;
    auto onStop() -> IoTask<void> override;
    auto onPadPush(Pad &, Sample sample) -> IoTask<void>;
    auto onPadEvent(Pad &, Event event) -> IoTask<void>;
    auto doPull() -> Task<void>;

    // Internal...
    struct Impl;
    std::unique_ptr<Impl> d;
    Pad                  &mInput;
    Pad                  &mOutput;
};

} // namespace nekoav