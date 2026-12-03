#include "no100f_achievements.h"
#include "no100f_recomp_achievements.h"
#include "rl_achievements.h"
#include "runtime_config.h"

#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace RuntimeConfigFile { bool testDevTools = false; }
namespace BuildInfo { const char* Version() noexcept { return "test"; } }
namespace {
no100f_achievements::EventCallbacks callbacks;
std::vector<std::string> calls;
bool connected = false;
bool quiet = false;
void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
}
namespace no100f_achievements {
void SubscribeEvents(EventCallbacks value) { callbacks = value; }
}
extern "C" {
void rl_ach_set_info(const char* game, const char* version) {
    calls.push_back(std::string("info:") + game + ":" + version);
}
int rl_ach_init(const char*, rl_ach_read_fn, void*) { return connected; }
int rl_ach_connected() { return connected; }
int rl_ach_quiet_toasts() { return quiet; }
void rl_ach_frame() { calls.push_back("frame"); }
void rl_ach_event(const char* name) { calls.push_back(std::string("event:") + name); }
void rl_ach_save_loaded() { calls.push_back("save"); }
void rl_ach_casual(const char* reason) { calls.push_back(std::string("casual:") + reason); }
void rl_ach_shutdown() { calls.push_back("shutdown"); }
}

int main() {
    try {
        using namespace no100f_recomp_achievements;
        using no100f_achievements::ObservationSource;
        Initialize();
        Require(callbacks.achievement && !QuietToasts(), "offline bridge");
        callbacks.achievement(nullptr, "Map", ObservationSource::Progress, true);
        Require(calls.size() == 1, "offline observations do not report");
        Shutdown();
        calls.clear();

        connected = true;
        quiet = true;
        RuntimeConfigFile::testDevTools = true;
        Initialize();
        callbacks.frame(nullptr);
        Require(QuietToasts(), "launcher quiet request");
        callbacks.achievement(nullptr, "Map", ObservationSource::Progress, false);
        callbacks.achievement(nullptr, "Shovel", ObservationSource::Progress, true);
        EndProgressScan();
        callbacks.achievement(nullptr, "Spring", ObservationSource::Progress, true);
        callbacks.saveRead(nullptr);
        callbacks.frame(nullptr);
        callbacks.achievement(nullptr, "Map", ObservationSource::Progress, false);
        callbacks.achievement(nullptr, "boss-black-knight", ObservationSource::BossDefeat, false);
        Require(calls == std::vector<std::string>{
            "info:frightworks-no100f:test", "frame", "casual:dev_tools",
            "save", "event:Map", "event:Shovel", "event:Spring",
            "save", "frame", "save", "event:Map", "event:boss-black-knight"},
            "events, prior progress, saves and dev tools are reported in order");
        connected = false;
        callbacks.frame(nullptr);
        Require(!QuietToasts(), "local toast resumes on disconnect");
        const auto count = calls.size();
        callbacks.achievement(nullptr, "Shovel", ObservationSource::Progress, true);
        Require(calls.size() == count, "disconnected observations do not report");
        Shutdown();
        Require(!callbacks.achievement, "shutdown removes callbacks");
        std::cout << "Recomp achievement bridge tests passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
