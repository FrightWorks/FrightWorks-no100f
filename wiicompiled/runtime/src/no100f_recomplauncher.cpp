#include "no100f_recomplauncher.h"

#include "build_info.h"
#include "launcher_channel.h"
#include "netplay_session.h"
#include "no100f_achievements.h"
#include "no100f_discord_status.h"

namespace no100f_recomplauncher {
namespace {

struct LauncherSink {
    void Event(std::string_view name, uint64_t frame) { LauncherChannel::Event(name, frame); }
    void SaveLoaded(uint64_t frame) { LauncherChannel::SaveLoaded(frame); }
    void Casual(std::string_view reason) { LauncherChannel::Casual(reason); }
    void Presence(std::string_view text) { LauncherChannel::Presence(text); }
};

LauncherSink g_launcherSink;
Relay<LauncherSink> g_launcherRelay(g_launcherSink);

}  // namespace

void Start() {
    if (!LauncherChannel::Start(kGameId, BuildInfo::Version())) return;
    no100f_achievements::ShowUnlocksThroughLauncher(&LauncherChannel::Quiet);
    no100f_achievements::EventCallbacks callbacks;
    callbacks.achievement = [](void*, const char* id, no100f_achievements::ObservationSource, bool) {
        g_launcherRelay.Achievement(id);
    };
    callbacks.saveRead = [](void*) { g_launcherRelay.SaveRead(); };
    callbacks.progressScan = [](void*) { g_launcherRelay.ProgressScan(); };
    callbacks.frame = [](void*) {
        Relay<LauncherSink>::Run run;
        run.devToolsRun = no100f_achievements::DevToolsRun();
        run.ineligible = no100f_achievements::Ineligible();
        run.netplay = NetplaySession::Active();
        g_launcherRelay.Frame(run);
        if (g_launcherRelay.PresenceDue()) {
            namespace ds = no100f_discord_status;
            g_launcherRelay.Presence(ds::OneLine(ds::Describe(ds::TakeSnapshot())));
        }
    };
    no100f_achievements::SubscribeEvents(callbacks);
}

void Shutdown() { LauncherChannel::Shutdown(); }

}  // namespace no100f_recomplauncher
