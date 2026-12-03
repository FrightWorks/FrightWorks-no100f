#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>

namespace no100f_achievements {

class NotificationQueue {
public:
    void Push(size_t index, uint64_t now) { pending_.push_back({index, now}); }

    // Called from both the render and game threads; only the game thread may start a sound.
    bool Advance(uint64_t now, bool ready, bool canStart) {
        if (hasLast_ && ready && lastReady_ && active_)
            elapsed_ += now - last_;
        last_ = now;
        hasLast_ = true;
        if (!ready) {
            lastReady_ = false;
            return false;
        }
        if (!lastReady_) readySince_ = now;
        lastReady_ = true;
        if (active_ && elapsed_ >= kDuration) {
            active_.reset();
            elapsed_ = 0;
        }
        if (!active_ && canStart && !pending_.empty() &&
            now - readySince_ >= kDelay && now - pending_.front().queued >= kDelay) {
            active_ = pending_.front().index;
            pending_.pop_front();
            return true;
        }
        return false;
    }

    std::optional<size_t> Visible() const { return lastReady_ ? active_ : std::nullopt; }

private:
    struct Pending { size_t index; uint64_t queued; };
    static constexpr uint64_t kDelay = 1000;
    static constexpr uint64_t kDuration = 4000;
    std::deque<Pending> pending_;
    std::optional<size_t> active_;
    uint64_t last_ = 0, readySince_ = 0, elapsed_ = 0;
    bool hasLast_ = false, lastReady_ = false;
};

} // namespace no100f_achievements
