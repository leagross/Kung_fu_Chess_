#include "kfc/server/disconnect_watch.hpp"

#include <algorithm>

namespace kfc::server {

DisconnectWatch::DisconnectWatch(int grace_ms) : grace_ms_(grace_ms) {}

void DisconnectWatch::report_disconnect(kfc::model::PieceColor color) {
    std::lock_guard<std::mutex> guard(mutex_);
    if (std::none_of(drops_.begin(), drops_.end(), [color](const Drop& d) { return d.color == color; })) {
        drops_.push_back(Drop{color, std::nullopt});
    }
    frozen_.store(true, std::memory_order_release);
}

DisconnectWatch::Tick DisconnectWatch::advance(std::chrono::steady_clock::time_point now) {
    std::lock_guard<std::mutex> guard(mutex_);

    for (Drop& drop : drops_) {
        if (!drop.deadline.has_value()) {
            drop.deadline = now + std::chrono::milliseconds(grace_ms_);
        }
    }
    if (drops_.empty()) {
        return {};
    }

    const Drop& first = drops_.front();
    int remaining_ms =
        static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(*first.deadline - now).count());
    if (remaining_ms <= 0) {
        Tick tick;
        tick.expired_for = first.color;
        drops_.clear();  // the match is decided; nobody else's countdown matters
        frozen_.store(false, std::memory_order_release);
        return tick;
    }

    // Ceil, so the display runs N..1 and then the match ends, never a lingering "0".
    int seconds_remaining = (remaining_ms + 999) / 1000;
    if (seconds_remaining == last_reported_second_) {
        return {};  // same whole second as last tick; nothing new to say
    }
    last_reported_second_ = seconds_remaining;

    Tick tick;
    tick.seconds_remaining = seconds_remaining;
    return tick;
}

bool DisconnectWatch::is_watching(kfc::model::PieceColor color) const {
    std::lock_guard<std::mutex> guard(mutex_);
    return std::any_of(drops_.begin(), drops_.end(),
                       [color](const Drop& d) { return d.color == color && d.deadline.has_value(); });
}

bool DisconnectWatch::cancel(kfc::model::PieceColor color) {
    std::lock_guard<std::mutex> guard(mutex_);
    if (std::erase_if(drops_, [color](const Drop& d) { return d.color == color; }) == 0) {
        return false;  // already expired, or never this colour's countdown
    }
    last_reported_second_ = -1;  // re-announce whoever is still missing
    frozen_.store(!drops_.empty(), std::memory_order_release);
    return true;
}

void DisconnectWatch::clear() {
    std::lock_guard<std::mutex> guard(mutex_);
    drops_.clear();
    last_reported_second_ = -1;
    frozen_.store(false, std::memory_order_release);
}

}  // namespace kfc::server
