#include "no100f_achievements.h"

#include "no100f_achievement_notifications.h"
#include "no100f_achievement_icons.h"
#include "no100f_unlock_sound.h"
#include "memory.h"
#include "no100f_game_state.h"
#include "runtime_config.h"
#include "runtime_log.h"

#include <atomic>
#include <chrono>
#include <mutex>
#include <optional>
#include <string_view>

namespace no100f_achievements {
namespace {
std::atomic<uint32_t> g_pendingBosses{0};
std::atomic<bool> g_overlayBlocked{true};
std::atomic<bool> g_loadedIneligibleSave{false};
// The load menu's listed slots marked by Developer tools (bit N = slot N), and whether it listed any this visit.
std::atomic<uint32_t> g_loadMenuMarked{0};
std::atomic<bool> g_loadMenuListed{false};
// A marked save was loaded: show the "achievements off" notice once play starts (overlay thread only after this).
std::atomic<bool> g_loadedNoticePending{false};
constexpr uint64_t kLoadedNoticeMilliseconds = 6000;
std::mutex g_notificationMutex;
NotificationQueue g_notifications;
HeldNotifications g_held;                    // under g_notificationMutex
std::atomic<bool (*)()> g_launcherQuiet{nullptr};  // set: RecompLauncher may show the toasts
AchievementEvents<kCount> g_events;
constexpr const char* kBossIds[] = {
    "boss-black-knight", "boss-green-ghost", "boss-redbeard", "boss-mastermind",
};

uint64_t NowMilliseconds() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

bool NotificationReady() {
    namespace gs = no100f_game_state;
    uint32_t mode = 0, control = 0, movie = 0, cutscene = 0;
    return gs::g_diagnosticLayoutVerified.load(std::memory_order_relaxed) &&
           !g_overlayBlocked.load(std::memory_order_relaxed) &&
           Memory::TryRead32(gs::kModeAddress, mode) && mode == gs::kModeInPlay &&
           Memory::TryRead32(gs::kPlayerControlAddress, control) && control == 1 &&
           Memory::TryRead32(gs::kMovieAddress, movie) && movie == 0 &&
           Memory::TryRead32(gs::kCutsceneManagerAddress, cutscene) && cutscene == 0;
}

// The unlocks this run has on disk already; ResetAll clears it (overlay thread, while Update runs on the game's).
std::array<std::atomic<bool>, kCount> g_recorded{};

bool Grant(const char* id, ObservationSource source) {
    if (Ineligible()) return true;  // nothing to retry: this run never unlocks
    size_t index = 0;
    for (; index < kCount; ++index)
        if (std::string_view(kEntries[index].id) == id) break;
    if (index == kCount) return false;
    if (g_recorded[index].load(std::memory_order_relaxed)) {
        g_events.Observe(index, id, source, false);
        return true;
    }
    std::error_code ec;
    bool created = false;
    if (!Unlock(Directory(), id, ec, &created)) {
        static std::chrono::steady_clock::time_point nextError{};
        const auto now = std::chrono::steady_clock::now();
        if (now >= nextError) {
            RT_LOGF(RT_TAG_RUNTIME, "[achievements] Couldn't save %s: %s\n", id, ec.message().c_str());
            nextError = now + std::chrono::seconds(30);
        }
        return false;
    }
    g_recorded[index].store(true, std::memory_order_relaxed);
    g_events.Observe(index, id, source, created);
    if (created) {
        std::lock_guard<std::mutex> lock(g_notificationMutex);
        if (g_launcherQuiet.load(std::memory_order_relaxed))
            g_held.Hold(index, NowMilliseconds());
        else
            g_notifications.Push(index, NowMilliseconds());
    }
    return true;
}
} // namespace

std::filesystem::path Directory() {
    return RuntimeConfigFile::ApplicationDataDirectory() / "Achievements";
}

bool ResetAll(std::string& problem) {
    std::vector<const char*> ids;
    for (const auto& entry : kEntries) ids.push_back(entry.id);
    if (!ResetMarkers(Directory(), ids, problem)) {
        RT_LOGF(RT_TAG_RUNTIME, "[achievements] Reset failed: %s\n", problem.c_str());
        return false;
    }
    for (auto& recorded : g_recorded) recorded.store(false, std::memory_order_relaxed);
    RT_LOGF(RT_TAG_RUNTIME, "[achievements] Reset: every local unlock removed\n");
    return true;
}

void SubscribeEvents(EventCallbacks callbacks) { g_events.Subscribe(callbacks); }

bool DevToolsRun() {
    static const bool on = RuntimeConfigFile::DevTools();  // latched: a run that started with them stays ineligible
    return on;
}

bool Ineligible() { return DevToolsRun() || g_loadedIneligibleSave.load(std::memory_order_relaxed); }

std::filesystem::path IneligibleSavesDirectory() {
    return RuntimeConfigFile::SavesDirectory() / "FrightWorks" / "achievements-ineligible";
}

void SaveRead(const std::string& file) {
    if (SaveMarked(IneligibleSavesDirectory(), file)) {
        if (!g_loadedIneligibleSave.exchange(true))
            RT_LOGF(RT_TAG_RUNTIME, "[achievements] %s was saved with Developer tools on: no unlocks for this run\n",
                    file.c_str());
        // With Developer tools on, every page already says achievements are off.
        if (!DevToolsRun()) g_loadedNoticePending.store(true, std::memory_order_relaxed);
    }
    g_events.SaveRead();
}

void SaveHeaderRead(const std::string& file) {
    const int slot = SlotNumber(file);
    if (slot < 0 || slot >= kLoadMenuSlots) return;
    if (SaveMarked(IneligibleSavesDirectory(), file))
        g_loadMenuMarked.fetch_or(1u << slot, std::memory_order_relaxed);
    else
        g_loadMenuMarked.fetch_and(~(1u << slot), std::memory_order_relaxed);
    g_loadMenuListed.store(true, std::memory_order_relaxed);
}

LoadMenuNote LoadMenuNotice() {
    namespace gs = no100f_game_state;
    uint32_t mode = 0, movie = 0;
    if (!gs::g_diagnosticLayoutVerified.load(std::memory_order_relaxed) ||
        !Memory::TryRead32(gs::kModeAddress, mode) || mode != gs::kModeLoadGame) {
        // Left the load menu: the next visit lists the slots again.
        g_loadMenuListed.store(false, std::memory_order_relaxed);
        g_loadMenuMarked.store(0, std::memory_order_relaxed);
        return {};
    }
    if (!g_loadMenuListed.load(std::memory_order_relaxed) || !Memory::TryRead32(gs::kMovieAddress, movie) || movie)
        return {};
    return DescribeMarkedSaves(g_loadMenuMarked.load(std::memory_order_relaxed));
}

bool LoadedSaveNotice(bool overlayBlocked) {
    static uint64_t shownUntil = 0;
    const uint64_t now = NowMilliseconds();
    if (now < shownUntil) return !overlayBlocked;
    g_overlayBlocked.store(overlayBlocked, std::memory_order_relaxed);
    if (!g_loadedNoticePending.load(std::memory_order_relaxed) || !NotificationReady()) return false;
    g_loadedNoticePending.store(false, std::memory_order_relaxed);
    shownUntil = now + kLoadedNoticeMilliseconds;
    RT_LOGF(RT_TAG_RUNTIME, "[achievements] showing the notice: achievements off for this run\n");
    return true;
}

void SaveWritten(const std::string& file) {
    const bool ineligible = Ineligible();
    std::error_code ec;
    if (!MarkSave(IneligibleSavesDirectory(), file, ineligible, ec))
        RT_LOGF(RT_TAG_RUNTIME, "[achievements] Couldn't %s %s as made with Developer tools: %s\n",
                ineligible ? "mark" : "unmark", file.c_str(), ec.message().c_str());
}

const Entry* NotificationEntry(bool overlayBlocked) {
    g_overlayBlocked.store(overlayBlocked, std::memory_order_relaxed);
    bool started = false;
    std::optional<size_t> index;
    const auto launcherQuiet = g_launcherQuiet.load(std::memory_order_relaxed);
    const bool quiet = launcherQuiet && launcherQuiet();
    {
        std::lock_guard<std::mutex> lock(g_notificationMutex);
        const uint64_t now = NowMilliseconds();
        if (launcherQuiet) {
            g_held.Release(now, quiet, [](size_t held, uint64_t at) { g_notifications.Push(held, at); });
            if (quiet) g_notifications.DropPending();
        }
        started = g_notifications.Advance(now, NotificationReady());
        index = g_notifications.Visible();
    }
    if (started) no100f_unlock_sound::Play();
    return index ? &kEntries[*index] : nullptr;
}

void ShowUnlocksThroughLauncher(bool (*quiet)()) { g_launcherQuiet.store(quiet, std::memory_order_relaxed); }

void BossDied(unsigned boss) {
    uint32_t mode = 0;
    if (boss < std::size(kBossIds) &&
        no100f_game_state::g_diagnosticLayoutVerified.load(std::memory_order_relaxed) &&
        Memory::TryRead32(no100f_game_state::kModeAddress, mode) && mode == no100f_game_state::kModeInPlay)
        g_pendingBosses.fetch_or(1u << boss, std::memory_order_relaxed);
}

void Update() {
    g_events.Frame();
    static std::chrono::steady_clock::time_point next{};
    const auto now = std::chrono::steady_clock::now();
    if (now < next) return;
    next = now + std::chrono::milliseconds(250);

    uint32_t bosses = g_pendingBosses.exchange(0, std::memory_order_relaxed);
    for (unsigned i = 0; i < std::size(kBossIds); ++i) {
        if ((bosses & (1u << i)) && !Grant(kBossIds[i], ObservationSource::BossDefeat))
            g_pendingBosses.fetch_or(1u << i, std::memory_order_relaxed);
    }
    uint32_t mode = 0, control = 0;
    if (!no100f_game_state::g_diagnosticLayoutVerified.load(std::memory_order_relaxed) ||
        !Memory::TryRead32(no100f_game_state::kModeAddress, mode) || mode != no100f_game_state::kModeInPlay ||
        !Memory::TryRead32(no100f_game_state::kPlayerControlAddress, control) || control != 1 ||
        !no100f_progress::Latest().valid)
        return;
    g_events.ProgressScan();
    Observe([](uint32_t address, uint32_t& value) { return Memory::TryRead32(address, value); },
            [](const char* id) { Grant(id, ObservationSource::Progress); });
}
} // namespace no100f_achievements

namespace no100f_achievement_icons {
std::filesystem::path CacheDirectory() {
    return RuntimeConfigFile::ApplicationDataDirectory() / "Cache" / "achievement-icons" / "v2";
}
} // namespace no100f_achievement_icons
