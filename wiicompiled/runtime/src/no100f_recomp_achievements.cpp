#include "no100f_recomp_achievements.h"

#include "build_info.h"
#include "no100f_achievements.h"
#include "runtime_config.h"
#include "runtime_log.h"
#include "rl_achievements.h"

#include <atomic>
#include <cstdlib>

namespace no100f_recomp_achievements {
namespace {
bool initialized = false;
bool connected = false;
bool recovering = true;
bool recoverySignaled = false;
bool casualSignaled = false;
std::atomic<bool> quiet{false};

void CheckConnection() {
    const bool now = rl_ach_connected() != 0;
    if (connected && !now)
        RT_LOGF(RT_TAG_RUNTIME, "[Recomp achievements] Connection lost; further achievements won't be reported this session.\n");
    connected = now;
    quiet.store(now && rl_ach_quiet_toasts(), std::memory_order_relaxed);
}

void Achievement(void*, const char* id, no100f_achievements::ObservationSource source, bool) {
    if (!connected) return;
    if (source == no100f_achievements::ObservationSource::Progress && recovering && !recoverySignaled) {
        if (!casualSignaled) {
            rl_ach_casual("restored_progress");
            casualSignaled = true;
        }
        rl_ach_save_loaded();
        recoverySignaled = true;
    }
    rl_ach_event(id);
    CheckConnection();
}

void SaveRead(void*) {
    recovering = true;
    recoverySignaled = false;
    if (connected) {
        rl_ach_save_loaded();
        CheckConnection();
    }
}

void Frame(void*) {
    rl_ach_frame();
    CheckConnection();
    if (connected && !casualSignaled && RuntimeConfigFile::DevTools()) {
        rl_ach_casual("dev_tools");
        casualSignaled = true;
        CheckConnection();
    }
}
}

void Initialize() {
    if (initialized) return;
    initialized = true;
    rl_ach_set_info("frightworks-no100f", BuildInfo::Version());
    connected = rl_ach_init("", nullptr, nullptr) != 0 && rl_ach_connected();
    const char* session = std::getenv("RL_SESSION");
    if (session && *session && !connected)
        RT_LOGF(RT_TAG_RUNTIME, "[Recomp achievements] Could not connect to the launcher; local achievements remain available.\n");
    no100f_achievements::SubscribeEvents({nullptr, Achievement, SaveRead, Frame});
}

void BeginProgressScan() {
    if (recovering) recoverySignaled = false;
}

void EndProgressScan() { recovering = false; }

bool QuietToasts() { return quiet.load(std::memory_order_relaxed); }

void Shutdown() {
    if (!initialized) return;
    no100f_achievements::SubscribeEvents({});
    rl_ach_shutdown();
    quiet.store(false, std::memory_order_relaxed);
    initialized = false;
    connected = false;
    recovering = true;
    recoverySignaled = false;
    casualSignaled = false;
}
}
