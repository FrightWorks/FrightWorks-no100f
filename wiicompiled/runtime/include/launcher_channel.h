#pragma once

// The RecompLauncher achievements channel: a local pipe (Windows) or Unix socket to the launcher that started the game,
// named by RL_SESSION. Written from RecompLauncher's public spec (elripalda/RecompAchievements docs/SPEC.md, version 1);
// no code from the RecompAchievements SDK. Wire format: launcher_channel_protocol.h.
//
// The game thread only queues; a worker thread does every connect, write and read, so a slow or missing launcher
// never stalls a frame. Without RL_SESSION (started without the launcher) nothing runs and every call is a no-op.
//
// What the worker does:
// - connects when RL_SESSION names a valid local address (Protocol::ParseSessionAddress), sends hello first on every
//   connection, then the queued lines in order, then the newest presence text;
// - a line counts as delivered once all of it was written; a write that doesn't finish within the write timeout, a
//   closed pipe or a read error ends the connection, and the line is sent again, whole, on the next one;
// - reconnects with a growing wait (0.25 s doubling to 10 s), sends hello again, then the casual reasons already
//   delivered (so a new connection never sees the session as cleaner than it was) and the lines still queued;
// - reads the launcher's lines: "quiet" sets Quiet() for the rest of that connection; "list" and "peek" are for
//   memory rules and the memory viewer, which an events-only game doesn't have, and are ignored like any unknown type.
//
// What the spec leaves open. Facts from RecompLauncher's own (GPL) code, as no100f-main read it on 2026-12-05 (not the
// SDK): hello's sdk, console, memory and version are ignored and a game id other than the launcher's is only logged;
// the launcher answers every hello with "quiet" (so quiet is per connection, as here); an events game gets no "list"
// unless its list has leaderboards or rich presence; check-ins are the launcher's own (every 180 s); it cuts a casual
// reason to 40 characters and presence to 128 (the caps here); it writes "\n" only; one connection at a time, with a
// spare pipe instance for a reconnect; a repeated event for an unlocked achievement is dropped without a toast.
// Still assumed (to ask the spec's author):
// - hello "sdk" for a client that isn't the SDK: we send kSdkName. "console" for GameCube isn't in the list: we send
//   kConsole. "memory": we send 0 (no memory to peek).
// - "frame": the spec doesn't say what it counts or from when; we send the game's 60 Hz VI retrace count since boot.
// - No acknowledgements: a line written just before the launcher drops the connection may be lost, and a line whose
//   write failed partway is sent again whole, so the launcher may see an event twice. save_loaded is not repeated
//   after a reconnect.
// - Characters: valid UTF-8 only; pipe names of letters, digits, '-', '_' and '.' only.

#include "launcher_channel_protocol.h"

#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

namespace LauncherChannel {

constexpr const char* kSessionVariable = "RL_SESSION";
constexpr const char* kSdkName = "frightworks/1";
constexpr const char* kConsole = "gc";

struct Options {
    std::string address;  // checked, ready to open: \\.\pipe\<name> or an absolute socket path
    Protocol::HelloInfo hello;

    // Timings; tests shorten some of them.
    std::chrono::milliseconds writeTimeout{250};       // a line not written in this time = disconnected
    std::chrono::milliseconds busyWait{100};           // pipe busy (or socket backlog full): wait this long ...
    int busyRetries = 4;                               // ... this many times
    std::chrono::milliseconds firstBackoff{250};       // first wait after a failed connect or a lost connection
    std::chrono::milliseconds maxBackoff{10000};
    std::chrono::milliseconds presenceInterval{5000};  // the spec's "at most about every 5 seconds"
    std::chrono::milliseconds shutdownFlush{500};      // Shutdown waits at most this long for queued lines
    std::chrono::milliseconds readPoll{50};            // how often the worker reads while connected and idle
    size_t queueLimit = 1024;                          // queued lines; past it new ones are dropped (and counted)
};

struct Stats {
    uint64_t connects = 0;     // connections made (the first one included)
    uint64_t disconnects = 0;  // connections lost
    uint64_t linesSent = 0;    // lines written whole (hello included)
    uint64_t dropped = 0;      // lines refused because the queue was full or the text was unusable
    uint64_t overlongInbound = 0;
    uint64_t invalidInbound = 0;
};

// One channel. The game uses the functions below, which own one Client; tests make their own.
class Client {
public:
    Client();
    ~Client();
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;

    // Starts the worker. False (and nothing runs) when it already runs or the address is empty.
    bool Start(Options options);

    // Queue a line. False when the channel isn't running, the text is unusable or the queue is full.
    bool Event(std::string_view name, uint64_t frame);
    bool SaveLoaded(uint64_t frame);
    bool Casual(std::string_view reason);  // once per reason and session; later calls with it return true
    // The newest text wins; it is sent when it differs from what the launcher last got and the presence interval allows.
    void Presence(std::string_view text);

    bool Quiet() const;      // the launcher shows the toasts: the game hides its own
    bool Connected() const;
    bool Running() const;
    Stats GetStats() const;

    // Sends what is queued for up to shutdownFlush, then closes. Safe to call twice; the Client can't start again.
    void Shutdown();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// ---- For the game -----------------------------------------------------------------------------------------------
// gameId is our RecompLauncher id ("frightworks-no100f"), version the build's version. Reads RL_SESSION; false when it
// is unset or refused (the reason is logged), and then every other call does nothing.
bool Start(std::string_view gameId, std::string_view version);
void Event(std::string_view name, uint64_t frame);  // frame: 60 Hz VI retrace count
void SaveLoaded(uint64_t frame);
void Casual(std::string_view reason);
void Presence(std::string_view text);
bool Quiet();
void Shutdown();

}  // namespace LauncherChannel
