#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace no100f_achievements {

enum class ObservationSource { Progress, BossDefeat };

struct EventCallbacks {
    void* context = nullptr;
    void (*achievement)(void*, const char*, ObservationSource, bool markerCreated) = nullptr;
    void (*saveRead)(void*) = nullptr;
    void (*frame)(void*) = nullptr;
    // Right before a progress scan (in play, the player in control), whose observations follow at once. The first scan
    // after a save read reports the progress that save already had.
    void (*progressScan)(void*) = nullptr;
};

// Subscribe and dispatch on the game thread, before gameplay starts. SaveRead may be called on any thread.
template <size_t Count>
class AchievementEvents {
public:
    void Subscribe(EventCallbacks callbacks) {
        callbacks_ = callbacks;
        reported_.fill(false);
    }

    void SaveRead() { pendingSaveReads_.fetch_add(1, std::memory_order_relaxed); }

    void Frame() {
        const uint32_t count = pendingSaveReads_.exchange(0, std::memory_order_relaxed);
        if (count) {
            reported_.fill(false);
            if (callbacks_.saveRead)
                for (uint32_t i = 0; i < count; ++i) callbacks_.saveRead(callbacks_.context);
        }
        if (callbacks_.frame) callbacks_.frame(callbacks_.context);
    }

    void ProgressScan() {
        if (callbacks_.progressScan) callbacks_.progressScan(callbacks_.context);
    }

    void Observe(size_t index, const char* id, ObservationSource source, bool markerCreated) {
        if (!callbacks_.achievement || index >= Count) return;
        if (source == ObservationSource::Progress && reported_[index]) return;
        reported_[index] = true;
        callbacks_.achievement(callbacks_.context, id, source, markerCreated);
    }

private:
    EventCallbacks callbacks_{};
    std::array<bool, Count> reported_{};
    std::atomic<uint32_t> pendingSaveReads_{0};
};

} // namespace no100f_achievements
