#pragma once

// Night of 100 Frights on RecompLauncher's achievements channel (launcher_channel.h, written from RecompLauncher's
// public spec, elripalda/RecompAchievements docs/SPEC.md version 1; no SDK code). Only when RecompLauncher started
// the game (RL_SESSION names a valid local pipe or socket); otherwise nothing runs.
//
// What goes to the launcher, from the local achievements' events (no100f_achievement_events.h):
// - "event" for every unlock the local code observes, named by its catalog id (no100f_achievement_catalog.inc),
//   also for achievements already earned: each full save load observes the save's progress again;
// - "save_loaded" for every full save load, sent right before the first progress scan after it, whose events (the
//   save's earlier progress) follow at once: RecompLauncher counts unlocks within 10 s of save_loaded as Casual, and
//   an event it gets again later can move an unlock up to Ranked, so earlier progress must never come later;
// - "casual" once a run can't unlock achievements: kCasualDevTools for a run with Developer tools on,
//   kCasualDevToolsSave after loading a save marked by them; such a run sends no events (the local code grants none);
//   kCasualNetplay once a network play session runs (human's call, 2026-12-05): its events still go, as Casual
//   unlocks, and local unlocks are unchanged;
// - "presence": the Discord status in one line (no100f_discord_status.h), when it changes; the channel sends it at
//   most every 5 s.
// "frame" is the 60 Hz VI retrace count since the game started. The list RecompLauncher hosts is
// recomplauncher-achievements.json at the repo root (its events are checked against the catalog in a test).

#include <cstdint>
#include <string>
#include <string_view>

namespace no100f_recomplauncher {

inline constexpr const char* kGameId = "frightworks-no100f";  // RecompLauncher's id: hello "game", the list's "game"
inline constexpr const char* kCasualDevTools = "dev_tools";
inline constexpr const char* kCasualDevToolsSave = "dev_tools_save";
inline constexpr const char* kCasualNetplay = "netplay";
inline constexpr uint64_t kPresenceEveryFrames = 60;  // sample the status about once a second

// What the game's events become on the channel. Pure (tests/no100f_recomplauncher_tests.cpp); Sink has the channel's
// Event, SaveLoaded, Casual and Presence. Game thread only.
template <typename Sink>
class Relay {
public:
    explicit Relay(Sink& sink) : sink_(sink) {}

    struct Run {
        bool devToolsRun = false;  // Developer tools were on at start (no100f_achievements::DevToolsRun)
        bool ineligible = false;   // nothing unlocks locally (no100f_achievements::Ineligible)
        bool netplay = false;      // a network play session runs (NetplaySession::Active, host side)
    };

    // Each retrace, after the frame's save loads (SaveRead) and before its unlocks. Each casual reason goes once; the
    // channel sends it again after a reconnect, so a session that was casual stays casual.
    void Frame(const Run& run) {
        ++frame_;
        if (run.devToolsRun && !devToolsSent_) {
            devToolsSent_ = true;
            sink_.Casual(kCasualDevTools);
        } else if (run.ineligible && !run.devToolsRun && !markedSaveSent_) {
            markedSaveSent_ = true;
            sink_.Casual(kCasualDevToolsSave);
        }
        if (run.netplay && !netplaySent_) {
            netplaySent_ = true;
            sink_.Casual(kCasualNetplay);
        }
        ineligible_ = run.ineligible;
    }
    bool PresenceDue() const { return frame_ % kPresenceEveryFrames == 0; }

    // A whole save was read from the card. save_loaded waits for the first progress scan after it: RecompLauncher keeps
    // unlocks within 10 s of save_loaded Casual, and a level's intro can run longer than that before the scan, whose
    // events are the save's earlier progress.
    void SaveRead() { loadPending_ = true; }
    void ProgressScan() {
        if (!loadPending_) return;
        loadPending_ = false;
        sink_.SaveLoaded(frame_);
    }
    void Achievement(const char* id) {
        if (!ineligible_) sink_.Event(id, frame_);
    }
    void Presence(const std::string& text) {
        if (text.empty() || text == presence_) return;
        presence_ = text;
        sink_.Presence(text);
    }

    uint64_t FrameCount() const { return frame_; }

private:
    Sink& sink_;
    uint64_t frame_ = 0;
    bool ineligible_ = false, devToolsSent_ = false, markedSaveSent_ = false, netplaySent_ = false;
    bool loadPending_ = false;
    std::string presence_;
};

// Game thread, before gameplay: connects when RL_SESSION is valid and subscribes to the achievements' events.
void Start();
// On the way out: sends what is queued for at most half a second.
void Shutdown();

}  // namespace no100f_recomplauncher
