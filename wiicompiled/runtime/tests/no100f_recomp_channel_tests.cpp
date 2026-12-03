#include "no100f_achievements.h"
#include "no100f_recomp_achievements.h"
#include "runtime_config.h"

#include <chrono>
#include <iostream>
#include <thread>

namespace RuntimeConfigFile { bool testDevTools = false; }
namespace BuildInfo { const char* Version() noexcept { return "test"; } }
namespace {
no100f_achievements::EventCallbacks callbacks;
}
namespace no100f_achievements {
void SubscribeEvents(EventCallbacks value) { callbacks = value; }
}

int main(int argc, char**) {
    using namespace no100f_recomp_achievements;
    Initialize();
    if (argc > 1) {
        callbacks.frame(nullptr);
        callbacks.achievement(nullptr, "Map", no100f_achievements::ObservationSource::Progress, true);
        const bool offline = !QuietToasts();
        Shutdown();
        return offline ? 0 : 1;
    }
    for (int i = 0; i < 200 && !QuietToasts(); ++i) {
        callbacks.frame(nullptr);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    if (!QuietToasts()) { std::cerr << "No quiet message\n"; Shutdown(); return 1; }
    callbacks.achievement(nullptr, "Map", no100f_achievements::ObservationSource::Progress, false);
    EndProgressScan();
    callbacks.achievement(nullptr, "boss-black-knight", no100f_achievements::ObservationSource::BossDefeat, true);
    callbacks.saveRead(nullptr);
    callbacks.achievement(nullptr, "Shovel", no100f_achievements::ObservationSource::Progress, true);
    for (int i = 0; i < 200 && QuietToasts(); ++i) {
        callbacks.frame(nullptr);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    if (QuietToasts()) { std::cerr << "Disconnected launcher still suppresses local toasts\n"; Shutdown(); return 1; }
    Shutdown();
    return 0;
}
