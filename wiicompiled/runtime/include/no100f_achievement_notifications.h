#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>

namespace no100f_achievements {

class NotificationQueue {
public:
    void Push(size_t index, uint64_t now) { pending_.push_back({index, now}); }

    // Each overlay frame. True when a notification starts showing (play the unlock sound then).
    bool Advance(uint64_t now, bool ready) {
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
        if (!active_ && !pending_.empty() &&
            now - readySince_ >= kDelay && now - pending_.front().queued >= kDelay) {
            active_ = pending_.front().index;
            pending_.pop_front();
            return true;
        }
        return false;
    }

    std::optional<size_t> Visible() const { return lastReady_ ? active_ : std::nullopt; }

    // RecompLauncher shows the toasts from now on: forget the ones not started yet (the one showing finishes).
    void DropPending() { pending_.clear(); }

private:
    struct Pending { size_t index; uint64_t queued; };
    static constexpr uint64_t kDelay = 1000;
    static constexpr uint64_t kDuration = 4000;
    std::deque<Pending> pending_;
    std::optional<size_t> active_;
    uint64_t last_ = 0, readySince_ = 0, elapsed_ = 0;
    bool hasLast_ = false, lastReady_ = false;
};

// While RecompLauncher started the game, a new unlock's toast (and sound) waits for the launcher's "quiet", which
// says the launcher shows the toast itself. Quiet: the held ones are dropped. No quiet within kHold of an unlock: its
// toast goes to the game's own queue with its unlock time, so the queue's own delay has passed by then.
class HeldNotifications {
public:
    static constexpr uint64_t kHold = 2000;

    void Hold(size_t index, uint64_t now) { held_.push_back({index, now}); }

    // Each overlay frame. push(index, unlockTime) hands one to the game's queue.
    template <typename Push>
    void Release(uint64_t now, bool quiet, Push push) {
        if (quiet) {
            held_.clear();
            return;
        }
        while (!held_.empty() && now - held_.front().at >= kHold) {
            push(held_.front().index, held_.front().at);
            held_.pop_front();
        }
    }

    bool Empty() const { return held_.empty(); }

private:
    struct Held { size_t index; uint64_t at; };
    std::deque<Held> held_;
};

} // namespace no100f_achievements
