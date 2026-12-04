/**
 * @file player.hpp
 * @author BusyStudent (fyw90mc@gmail.com)
 * @brief The easy to use player class. high level API.
 * @version 0.1
 * @date 2026-07-05
 * 
 * @copyright Copyright (c) 2026
 * 
 */
#pragma once

#include <nekoav/context.hpp>
#include <nekoav/defines.hpp>
#include <memory>

namespace nekoav {

// Forward declarations
class VideoRenderer;
class Message;

// High level player class
class NEKOAV_API Player {
public:
    Player(Player &&);
    Player();
    ~Player();

    // Async shutdown, must call only once and after all tasks are done
    auto shutdown() -> Task<void>;

    // State
    auto play() -> void;
    auto stop() -> void;
    auto pause() -> void; 
    auto seek(Timestamp ts) -> void;

    // Query state
    auto state() const -> State;
    auto position() const -> std::optional<Timestamp>;
    auto duration() const -> std::optional<Duration>;
    auto readMessage() const -> Task<Message>;

    // Set current play url, it will stop playing if it is playing
    auto setUrl(std::string_view url) -> void;
    auto setRenderer(std::shared_ptr<VideoRenderer> renderer) -> void;
private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

    
} // namespace nekoav