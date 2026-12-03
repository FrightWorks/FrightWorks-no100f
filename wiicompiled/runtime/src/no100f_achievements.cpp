#include "no100f_achievements.h"

#include "memory.h"
#include "no100f_game_state.h"
#include "runtime_config.h"
#include "runtime_log.h"

#include <atomic>
#include <chrono>
#include <string_view>

namespace no100f_achievements {
namespace {
std::atomic<uint32_t> g_pendingBosses{0};
constexpr const char* kBossIds[] = {
    "boss-black-knight", "boss-green-ghost", "boss-redbeard", "boss-mastermind",
};

bool Grant(const char* id) {
    static std::array<bool, kCount> recorded{};
    size_t index = 0;
    for (; index < kCount; ++index)
        if (std::string_view(kEntries[index].id) == id) break;
    if (index == kCount) return false;
    if (recorded[index]) return true;
    std::error_code ec;
    if (!Unlock(Directory(), id, ec)) {
        static std::chrono::steady_clock::time_point nextError{};
        const auto now = std::chrono::steady_clock::now();
        if (now >= nextError) {
            RT_LOGF(RT_TAG_RUNTIME, "[achievements] Couldn't save %s: %s\n", id, ec.message().c_str());
            nextError = now + std::chrono::seconds(30);
        }
        return false;
    }
    recorded[index] = true;
    return true;
}
} // namespace

std::filesystem::path Directory() {
    return RuntimeConfigFile::ApplicationDataDirectory() / "Achievements";
}

void BossDied(unsigned boss) {
    uint32_t mode = 0;
    if (boss < std::size(kBossIds) &&
        no100f_game_state::g_diagnosticLayoutVerified.load(std::memory_order_relaxed) &&
        Memory::TryRead32(no100f_game_state::kModeAddress, mode) && mode == no100f_game_state::kModeInPlay)
        g_pendingBosses.fetch_or(1u << boss, std::memory_order_relaxed);
}

void Update() {
    static std::chrono::steady_clock::time_point next{};
    const auto now = std::chrono::steady_clock::now();
    if (now < next) return;
    next = now + std::chrono::milliseconds(250);

    uint32_t bosses = g_pendingBosses.exchange(0, std::memory_order_relaxed);
    for (unsigned i = 0; i < std::size(kBossIds); ++i) {
        if ((bosses & (1u << i)) && !Grant(kBossIds[i]))
            g_pendingBosses.fetch_or(1u << i, std::memory_order_relaxed);
    }
    uint32_t mode = 0, control = 0;
    if (!no100f_game_state::g_diagnosticLayoutVerified.load(std::memory_order_relaxed) ||
        !Memory::TryRead32(no100f_game_state::kModeAddress, mode) || mode != no100f_game_state::kModeInPlay ||
        !Memory::TryRead32(no100f_game_state::kPlayerControlAddress, control) || control != 1 ||
        !no100f_progress::Latest().valid)
        return;
    Observe([](uint32_t address, uint32_t& value) { return Memory::TryRead32(address, value); },
            [](const char* id) { Grant(id); });
}
} // namespace no100f_achievements
