#include "no100f_achievements.h"

#include "no100f_achievement_notifications.h"
#include "no100f_achievement_icons.h"
#include "memory.h"
#include "no100f_game_state.h"
#include "ppc_runtime.h"
#include "runtime_config.h"
#include "runtime_log.h"

#include <atomic>
#include <chrono>
#include <mutex>
#include <string_view>

extern "C" void func_8003D074(CpuContext* ctx);

namespace no100f_achievements {
namespace {
std::atomic<uint32_t> g_pendingBosses{0};
std::atomic<bool> g_overlayBlocked{true};
std::atomic<bool> g_loadedIneligibleSave{false};
std::mutex g_notificationMutex;
NotificationQueue g_notifications;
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

bool Grant(const char* id, ObservationSource source) {
    if (Ineligible()) return true;  // nothing to retry: this run never unlocks
    static std::array<bool, kCount> recorded{};
    size_t index = 0;
    for (; index < kCount; ++index)
        if (std::string_view(kEntries[index].id) == id) break;
    if (index == kCount) return false;
    if (recorded[index]) {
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
    recorded[index] = true;
    g_events.Observe(index, id, source, created);
    if (created) {
        std::lock_guard<std::mutex> lock(g_notificationMutex);
        g_notifications.Push(index, NowMilliseconds());
    }
    return true;
}
} // namespace

std::filesystem::path Directory() {
    return RuntimeConfigFile::ApplicationDataDirectory() / "Achievements";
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
    if (SaveMarked(IneligibleSavesDirectory(), file) && !g_loadedIneligibleSave.exchange(true))
        RT_LOGF(RT_TAG_RUNTIME, "[achievements] %s was saved with Developer tools on: no unlocks for this run\n",
                file.c_str());
    g_events.SaveRead();
}

void SaveWritten(const std::string& file) {
    const bool ineligible = Ineligible();
    std::error_code ec;
    if (!MarkSave(IneligibleSavesDirectory(), file, ineligible, ec))
        RT_LOGF(RT_TAG_RUNTIME, "[achievements] Couldn't %s %s as made with Developer tools: %s\n",
                ineligible ? "mark" : "unmark", file.c_str(), ec.message().c_str());
}

void PlayPendingNotification(CpuContext* ctx) {
    bool play = false;
    {
        std::lock_guard<std::mutex> lock(g_notificationMutex);
        play = g_notifications.Advance(NowMilliseconds(), NotificationReady(), true);
    }
    if (!play) return;

    // sndfx_pu_token, a pickup sound from the game's global bank.
    const CpuContext saved = *ctx;
    // Give the guest callee its own caller frame, including the ABI's LR save slot.
    if (ctx->gpr[1] < 64 || !Memory::Contains(ctx->gpr[1] - 64, 64) ||
        !Memory::TryWrite32(ctx->gpr[1] - 64, ctx->gpr[1])) {
        RT_LOGF(RT_TAG_RUNTIME, "[achievements] Couldn't prepare the unlock sound's guest stack\n");
        return;
    }
    ctx->gpr[1] -= 64;
    ctx->gpr[3] = 0x197BB0D3;
    ctx->gpr[4] = 0x7F;
    ctx->gpr[5] = 0;
    ctx->gpr[6] = 0;
    ctx->fpr[1].d = 1.0;
    ctx->fpr[2].d = 1.0;
    ctx->fpr[3].d = 0.0;
    func_8003D074(ctx);
    const uint32_t handle = ctx->gpr[3];
    *ctx = saved;
    if (handle == 0 || handle >= 0xFFFFFFFE)
        RT_LOGF(RT_TAG_RUNTIME, "[achievements] Couldn't play the unlock sound (handle %08X)\n", handle);
}

const Entry* NotificationEntry(bool overlayBlocked) {
    g_overlayBlocked.store(overlayBlocked, std::memory_order_relaxed);
    std::lock_guard<std::mutex> lock(g_notificationMutex);
    g_notifications.Advance(NowMilliseconds(), NotificationReady(), false);
    const auto index = g_notifications.Visible();
    return index ? &kEntries[*index] : nullptr;
}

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
    Observe([](uint32_t address, uint32_t& value) { return Memory::TryRead32(address, value); },
            [](const char* id) { Grant(id, ObservationSource::Progress); });
}
} // namespace no100f_achievements

namespace no100f_achievement_icons {
std::filesystem::path CacheDirectory() {
    return RuntimeConfigFile::ApplicationDataDirectory() / "Cache" / "achievement-icons" / "v1";
}
} // namespace no100f_achievement_icons
