// The events of the server (GET /events): every open page reads all of them, each at its own pace.

#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <utility>

namespace ai_desktop {

// Keeps the newest events only, whether anybody reads or not. A reader holds nothing here but a number, so one that is
// gone or does not read leaves nothing behind; one that fell too far back is told so, and starts anew.
class EventBus {
public:
    enum class Read { kEvent, kNone, kTooFarBehind };

    explicit EventBus(std::size_t keep = 256) : keep_(keep) {}

    void push(std::string event) {
        std::lock_guard<std::mutex> lock(mutex_);
        events_.push_back(std::move(event));
        ++end_;
        if (events_.size() > keep_) events_.pop_front();
    }

    // The place of a new reader: it gets what is pushed from here on.
    std::uint64_t end() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return end_;
    }

    // The event at `place`, which moves on by one.
    Read next(std::uint64_t& place, std::string& event) const {
        std::lock_guard<std::mutex> lock(mutex_);
        if (place >= end_) return Read::kNone;
        const std::uint64_t oldest = end_ - events_.size();
        if (place < oldest) return Read::kTooFarBehind;
        event = events_[static_cast<std::size_t>(place - oldest)];
        ++place;
        return Read::kEvent;
    }

private:
    const std::size_t keep_;
    mutable std::mutex mutex_;
    std::deque<std::string> events_;
    std::uint64_t end_ = 0;  // how many were ever pushed
};

}  // namespace ai_desktop
