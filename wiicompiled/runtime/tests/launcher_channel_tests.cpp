// launcher_channel.cpp against a stand-in launcher this test hosts itself: a named pipe server (Windows) or a Unix
// socket server. Checks the lines, a busy pipe, reconnecting, write timeouts, shutdown and refused addresses.

#include "launcher_channel.h"

#include <chrono>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
using LauncherChannel::Client;
using LauncherChannel::Options;

static void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

static bool WaitFor(const std::function<bool()>& condition, std::chrono::milliseconds timeout) {
    const auto deadline = Clock::now() + timeout;
    while (Clock::now() < deadline) {
        if (condition()) return true;
        std::this_thread::sleep_for(5ms);
    }
    return condition();
}

static int g_serial = 0;

// The launcher's side of one channel: one pipe instance or one listening socket, one client at a time.
class FakeLauncher {
public:
#if defined(_WIN32)
    explicit FakeLauncher(DWORD inBuffer = 65536) : inBuffer_(inBuffer) {
        address_ = "\\\\.\\pipe\\frightworks-lc-test-" + std::to_string(::GetCurrentProcessId()) + "-" +
                   std::to_string(++g_serial);
        pipe_ = ::CreateNamedPipeA(address_.c_str(), PIPE_ACCESS_DUPLEX,
                                   PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_NOWAIT | PIPE_REJECT_REMOTE_CLIENTS, 1,
                                   65536, inBuffer_, 0, nullptr);
        Require(pipe_ != INVALID_HANDLE_VALUE, "create the test pipe");
        Listen();
    }
    ~FakeLauncher() {
        if (squatter_ != INVALID_HANDLE_VALUE) ::CloseHandle(squatter_);
        ::CloseHandle(pipe_);
    }

    // Waits for a client to connect.
    void Accept(std::chrono::milliseconds timeout = 3000ms) {
        Require(WaitFor([&] { return Listen(); }, timeout), "client did not connect");
        bytes_.clear();
    }

    // Ends the connection, as a launcher that drops a client would, and waits for the next one.
    void Drop() {
        ::DisconnectNamedPipe(pipe_);
        bytes_.clear();
        Listen();
    }

    // Takes the only pipe instance with another client, so the next one finds the pipe busy.
    void Occupy() {
        squatter_ = ::CreateFileA(address_.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        Require(squatter_ != INVALID_HANDLE_VALUE, "occupy the pipe");
        Require(Listen(), "squatter connected");
    }
    void Release() {
        ::CloseHandle(squatter_);
        squatter_ = INVALID_HANDLE_VALUE;
        Drop();
    }

    void Send(const std::string& data) {
        size_t sent = 0;
        const auto deadline = Clock::now() + 5s;
        while (sent < data.size()) {
            Require(Clock::now() < deadline, "send to the client timed out");
            DWORD written = 0;
            const DWORD chunk = static_cast<DWORD>(std::min<size_t>(data.size() - sent, 16384));
            Require(::WriteFile(pipe_, data.data() + sent, chunk, &written, nullptr) != FALSE, "write to the client");
            sent += written;
            if (written == 0) std::this_thread::sleep_for(1ms);
        }
    }

private:
    bool Listen() {
        return ::ConnectNamedPipe(pipe_, nullptr) || ::GetLastError() == ERROR_PIPE_CONNECTED;
    }
    bool ReadSome() {
        char buffer[4096];
        DWORD count = 0;
        if (::ReadFile(pipe_, buffer, sizeof(buffer), &count, nullptr) && count) {
            bytes_.append(buffer, count);
            return true;
        }
        return false;
    }

    DWORD inBuffer_;
    HANDLE pipe_ = INVALID_HANDLE_VALUE;
    HANDLE squatter_ = INVALID_HANDLE_VALUE;
#else
    explicit FakeLauncher(int receiveBuffer = 0) : receiveBuffer_(receiveBuffer) {
        address_ = "/tmp/frightworks-lc-test-" + std::to_string(::getpid()) + "-" + std::to_string(++g_serial);
        ::unlink(address_.c_str());
        listen_ = ::socket(AF_UNIX, SOCK_STREAM, 0);
        Require(listen_ >= 0, "socket");
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        std::memcpy(address.sun_path, address_.c_str(), address_.size() + 1);
        Require(::bind(listen_, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0, "bind");
        // Backlog 0: one connection may wait to be accepted; the next finds the socket busy (EAGAIN).
        Require(::listen(listen_, 0) == 0, "listen");
    }
    ~FakeLauncher() {
        if (conn_ >= 0) ::close(conn_);
        if (squatter_ >= 0) ::close(squatter_);
        ::close(listen_);
        ::unlink(address_.c_str());
    }

    void Accept(std::chrono::milliseconds timeout = 3000ms) {
        pollfd pending{listen_, POLLIN, 0};
        Require(::poll(&pending, 1, static_cast<int>(timeout.count())) > 0, "client did not connect");
        if (conn_ >= 0) ::close(conn_);
        conn_ = ::accept(listen_, nullptr, nullptr);
        Require(conn_ >= 0, "accept");
        if (receiveBuffer_ > 0) ::setsockopt(conn_, SOL_SOCKET, SO_RCVBUF, &receiveBuffer_, sizeof(receiveBuffer_));
        ::fcntl(conn_, F_SETFL, ::fcntl(conn_, F_GETFL, 0) | O_NONBLOCK);
        bytes_.clear();
    }

    void Drop() {
        if (conn_ >= 0) ::close(conn_);
        conn_ = -1;
        bytes_.clear();
    }

    void Occupy() {
        squatter_ = ::socket(AF_UNIX, SOCK_STREAM, 0);
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        std::memcpy(address.sun_path, address_.c_str(), address_.size() + 1);
        Require(::connect(squatter_, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0, "occupy");
    }
    void Release() {
        const int taken = ::accept(listen_, nullptr, nullptr);
        Require(taken >= 0, "accept the squatter");
        ::close(taken);
        ::close(squatter_);
        squatter_ = -1;
    }

    void Send(const std::string& data) {
        size_t sent = 0;
        const auto deadline = Clock::now() + 5s;
        while (sent < data.size()) {
            Require(Clock::now() < deadline, "send to the client timed out");
            const ssize_t written = ::send(conn_, data.data() + sent, data.size() - sent, MSG_NOSIGNAL);
            if (written > 0) {
                sent += static_cast<size_t>(written);
            } else {
                Require(errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR, "send to the client");
                std::this_thread::sleep_for(1ms);
            }
        }
    }

private:
    bool ReadSome() {
        char buffer[4096];
        const ssize_t count = ::recv(conn_, buffer, sizeof(buffer), 0);
        if (count > 0) {
            bytes_.append(buffer, static_cast<size_t>(count));
            return true;
        }
        return false;
    }

    int receiveBuffer_;
    int listen_ = -1;
    int conn_ = -1;
    int squatter_ = -1;
#endif

public:
    const std::string& Address() const { return address_; }

    // The next line from the client, without its newline.
    std::string ReadLine(std::chrono::milliseconds timeout = 3000ms) {
        const auto deadline = Clock::now() + timeout;
        for (;;) {
            const size_t newline = bytes_.find('\n');
            if (newline != std::string::npos) {
                std::string line = bytes_.substr(0, newline);
                bytes_.erase(0, newline + 1);
                return line;
            }
            Require(Clock::now() < deadline, "no line from the client (have: " + bytes_.substr(0, 200) + ")");
            if (!ReadSome()) std::this_thread::sleep_for(2ms);
        }
    }

    bool NothingFor(std::chrono::milliseconds wait) {
        const auto deadline = Clock::now() + wait;
        while (Clock::now() < deadline) {
            if (bytes_.find('\n') != std::string::npos) return false;
            if (!ReadSome()) std::this_thread::sleep_for(2ms);
        }
        return bytes_.find('\n') == std::string::npos;
    }

private:
    std::string address_;
    std::string bytes_;
};

static Options TestOptions(const FakeLauncher& launcher) {
    Options options;
    options.address = launcher.Address();
    options.hello.sdk = "frightworks/1";
    options.hello.console = "gc";
    options.hello.game = "frightworks-no100f";
    options.hello.version = "test";
    options.firstBackoff = 20ms;
    options.maxBackoff = 200ms;
    options.presenceInterval = 300ms;
    options.readPoll = 10ms;
    return options;
}

static const std::string kHello =
    "{\"t\":\"hello\",\"sdk\":\"frightworks/1\",\"console\":\"gc\",\"memory\":0,\"game\":\"frightworks-no100f\","
    "\"version\":\"test\"}";

static std::string EventText(const std::string& name, uint64_t frame) {
    return "{\"t\":\"event\",\"name\":\"" + name + "\",\"frame\":" + std::to_string(frame) + "}";
}

static void TestLines() {
    FakeLauncher launcher;
    Client client;
    Require(client.Start(TestOptions(launcher)), "start");
    Require(!client.Start(TestOptions(launcher)), "second start refused");
    launcher.Accept();
    Require(launcher.ReadLine() == kHello, "hello first");
    Require(client.Event("beat_the_creeper", 100), "event queued");
    Require(client.SaveLoaded(200), "save_loaded queued");
    Require(client.Casual("dev menu"), "casual queued");
    Require(client.Casual("dev menu"), "casual again is fine");
    Require(!client.Event("", 1), "empty event name refused");
    Require(!client.Event(std::string(LauncherChannel::Protocol::kMaxNameBytes + 1, 'n'), 1), "long name refused");
    Require(!client.Casual(std::string(LauncherChannel::Protocol::kMaxCasualBytes + 1, 'c')), "long reason refused");
    Require(launcher.ReadLine() == EventText("beat_the_creeper", 100), "event line");
    Require(launcher.ReadLine() == "{\"t\":\"save_loaded\",\"frame\":200}", "save_loaded line");
    Require(launcher.ReadLine() == "{\"t\":\"casual\",\"reason\":\"dev menu\"}", "casual line");
    Require(launcher.NothingFor(100ms), "a repeated casual reason is sent once");

    // Presence: sent at once, then at most once per interval, newest text only, nothing when unchanged.
    client.Presence("Hedge Maze");
    Require(launcher.ReadLine() == "{\"t\":\"presence\",\"text\":\"Hedge Maze\"}", "first presence");
    client.Presence("B");
    client.Presence("Coast");
    Require(launcher.NothingFor(150ms), "presence waits for its interval");
    Require(launcher.ReadLine() == "{\"t\":\"presence\",\"text\":\"Coast\"}", "newest presence only");
    // Within the interval of that send: events don't wait for the presence that does.
    client.Presence("Mansion");
    client.Event("e", 1);
    Require(launcher.ReadLine() == EventText("e", 1), "event before the waiting presence");
    Require(launcher.ReadLine() == "{\"t\":\"presence\",\"text\":\"Mansion\"}", "presence after its interval");
    client.Presence("Mansion");
    Require(launcher.NothingFor(400ms), "unchanged presence not sent again");

    // From the launcher: quiet, with junk, unknown types and an overlong line around it.
    Require(!client.Quiet(), "not quiet before the launcher says so");
    launcher.Send("not json\n{\"t\":\"list\",\"achievements\":[{\"id\":1,\"event\":\"x\"}]}\n");
    launcher.Send("{\"t\":\"peek\",\"address\":0,\"size\":4,\"seq\":1}\n{\"t\":\"later\"}\n");
    launcher.Send(std::string(LauncherChannel::Protocol::kMaxInboundLine + 100, 'x') + "\n");
    Require(WaitFor([&] { return client.GetStats().overlongInbound == 1; }, 3000ms), "overlong line counted");
    Require(!client.Quiet(), "still not quiet");
    launcher.Send("{\"t\":\"quiet\"}\n");
    Require(WaitFor([&] { return client.Quiet(); }, 2000ms), "quiet");
    Require(client.GetStats().invalidInbound == 1, "one invalid line");
    Require(launcher.NothingFor(50ms), "no answer to list or peek");
    Require(client.Connected(), "still connected");

    const auto stats = client.GetStats();
    Require(stats.connects == 1 && stats.disconnects == 0, "one connection");
    Require(stats.dropped == 3, "two refused names and a refused reason counted");
    client.Shutdown();
    Require(!client.Running() && !client.Event("late", 1), "nothing queued after shutdown");
}

static void TestReconnect() {
    FakeLauncher launcher;
    Client client;
    client.Start(TestOptions(launcher));
    launcher.Accept();
    Require(launcher.ReadLine() == kHello, "hello");
    client.Casual("cheat");
    Require(launcher.ReadLine() == "{\"t\":\"casual\",\"reason\":\"cheat\"}", "casual");
    client.Presence("Here");
    Require(launcher.ReadLine() == "{\"t\":\"presence\",\"text\":\"Here\"}", "presence");
    launcher.Send("{\"t\":\"quiet\"}\n");
    Require(WaitFor([&] { return client.Quiet(); }, 2000ms), "quiet");

    launcher.Drop();
    Require(WaitFor([&] { return !client.Connected(); }, 2000ms), "client saw the drop");
    Require(!client.Quiet(), "quiet ends with the connection");
    client.Event("while_away", 7);
    launcher.Accept();
    Require(launcher.ReadLine() == kHello, "hello again");
    Require(launcher.ReadLine() == "{\"t\":\"casual\",\"reason\":\"cheat\"}", "casual again after hello");
    Require(launcher.ReadLine() == EventText("while_away", 7), "event queued while away");
    Require(launcher.ReadLine(1000ms) == "{\"t\":\"presence\",\"text\":\"Here\"}", "presence again");
    const auto stats = client.GetStats();
    Require(stats.connects == 2 && stats.disconnects == 1, "two connections");
    client.Shutdown();
}

static void TestBusy() {
    FakeLauncher launcher;
    launcher.Occupy();
    Client client;
    Options options = TestOptions(launcher);
    options.busyWait = 100ms;
    options.busyRetries = 10;
    options.firstBackoff = 5000ms;  // a failed first try would show as no connection within the test's wait
    client.Start(options);
    std::this_thread::sleep_for(250ms);
    Require(!client.Connected(), "not connected while the pipe is busy");
    launcher.Release();
    launcher.Accept(1500ms);
    Require(launcher.ReadLine() == kHello, "hello after waiting for the busy pipe");
    Require(client.GetStats().connects == 1, "connected on the first try");
    client.Shutdown();
}

static void TestNoLauncherYet() {
    std::string address;
    Client client;
    {
        FakeLauncher gone;
        address = gone.Address();
    }
    Options options;
    options.address = address;
    options.firstBackoff = 20ms;
    options.maxBackoff = 50ms;
    client.Start(options);
    client.Event("early", 1);
    std::this_thread::sleep_for(150ms);
    Require(!client.Connected(), "nobody to connect to");
    const auto started = Clock::now();
    client.Shutdown();
    Require(Clock::now() - started < 700ms, "shutdown without a launcher is quick");
}

static void TestWriteTimeout() {
#if defined(_WIN32)
    FakeLauncher launcher(4096);
#else
    FakeLauncher launcher(4096);
#endif
    Client client;
    Options options = TestOptions(launcher);
    options.queueLimit = 100000;
    options.writeTimeout = 400ms;
    client.Start(options);
    launcher.Accept();
    // The launcher stops reading; the client keeps writing until a write times out. The connection must end about
    // one write timeout after the last line that went through, not before.
    const std::string name(200, 'w');
    constexpr uint64_t kCount = 20000;
    // Watched from its own thread from the start: the stall can begin while lines are still being queued.
    std::chrono::milliseconds stalled{-1};
    std::thread watcher([&] {
        uint64_t lastSent = 0;
        auto lastChange = Clock::now();
        const auto deadline = Clock::now() + 10s;
        while (Clock::now() < deadline) {
            const auto stats = client.GetStats();
            const auto now = Clock::now();
            if (stats.linesSent != lastSent) {
                lastSent = stats.linesSent;
                lastChange = now;
            }
            if (stats.disconnects >= 1) {
                stalled = std::chrono::duration_cast<std::chrono::milliseconds>(now - lastChange);
                return;
            }
            std::this_thread::sleep_for(1ms);
        }
    });
    for (uint64_t i = 0; i < kCount; ++i) client.Event(name, i);
    watcher.join();
    Require(stalled.count() >= 0, "write never timed out");
    Require(stalled >= 350ms && stalled <= 2000ms,
            "disconnected " + std::to_string(stalled.count()) + " ms after the last line went through");
    launcher.Drop();
    launcher.Accept();
    Require(launcher.ReadLine() == kHello, "hello on the new connection");
    // The lines the old connection took are gone with it; the rest come in order, the last one included.
    uint64_t previous = 0;
    bool first = true;
    for (;;) {
        const std::string line = launcher.ReadLine(5000ms);
        const std::string prefix = "{\"t\":\"event\",\"name\":\"" + name + "\",\"frame\":";
        Require(line.rfind(prefix, 0) == 0, "event line after reconnect");
        const uint64_t frame = std::stoull(line.substr(prefix.size()));
        Require(first || frame == previous + 1, "events in order without gaps");
        Require(frame > 0, "some events went to the first connection");
        first = false;
        previous = frame;
        if (frame == kCount - 1) break;
    }
    client.Shutdown();
}

static void TestShutdownFlush() {
    {
        FakeLauncher launcher;
        Client client;
        client.Start(TestOptions(launcher));
        launcher.Accept();
        Require(launcher.ReadLine() == kHello, "hello");
        for (uint64_t i = 0; i < 5; ++i) client.Event("last", i);
        client.Shutdown();
        for (uint64_t i = 0; i < 5; ++i) Require(launcher.ReadLine() == EventText("last", i), "flushed at shutdown");
    }
    {
        // A launcher that stopped reading: shutdown still ends within about the flush time.
        FakeLauncher launcher(4096);
        Client client;
        Options options = TestOptions(launcher);
        options.queueLimit = 100000;
        options.writeTimeout = 5000ms;
        client.Start(options);
        launcher.Accept();
        for (uint64_t i = 0; i < 20000; ++i) client.Event(std::string(200, 's'), i);
        std::this_thread::sleep_for(100ms);
        const auto started = Clock::now();
        client.Shutdown();
        const auto took = Clock::now() - started;
        Require(took < 900ms, "shutdown took " +
                                  std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(took).count()) +
                                  " ms with a stalled launcher");
    }
}

static void SetSession(const char* value) {
#if defined(_WIN32)
    ::_putenv_s(LauncherChannel::kSessionVariable, value);
#else
    if (*value) ::setenv(LauncherChannel::kSessionVariable, value, 1);
    else ::unsetenv(LauncherChannel::kSessionVariable);
#endif
}

static void TestGameApi() {
    SetSession("");
    Require(!LauncherChannel::Start("frightworks-no100f", "test"), "no RL_SESSION: off");
    LauncherChannel::Event("ignored", 1);  // no-ops while off
    Require(!LauncherChannel::Quiet(), "not quiet while off");
#if defined(_WIN32)
    SetSession("\\\\127.0.0.1\\pipe\\RecompLauncher-x");
    Require(!LauncherChannel::Start("frightworks-no100f", "test"), "remote pipe refused");
    SetSession("\\\\.\\pipe\\..\\..\\UNC\\127.0.0.1\\c$");
    Require(!LauncherChannel::Start("frightworks-no100f", "test"), "pipe path trick refused");
#endif
    SetSession("tcp:5555:key");
    Require(!LauncherChannel::Start("frightworks-no100f", "test"), "tcp form refused");

    FakeLauncher launcher;
    SetSession(launcher.Address().c_str());
    Require(LauncherChannel::Start("frightworks-no100f", "1.2.3"), "valid RL_SESSION starts");
    launcher.Accept();
    Require(launcher.ReadLine() ==
                "{\"t\":\"hello\",\"sdk\":\"frightworks/1\",\"console\":\"gc\",\"memory\":0,"
                "\"game\":\"frightworks-no100f\",\"version\":\"1.2.3\"}",
            "game hello");
    LauncherChannel::Event("beat_game", 99);
    LauncherChannel::SaveLoaded(5);
    LauncherChannel::Casual("save state");
    LauncherChannel::Presence("Title screen");
    Require(launcher.ReadLine() == EventText("beat_game", 99), "game event");
    Require(launcher.ReadLine() == "{\"t\":\"save_loaded\",\"frame\":5}", "game save_loaded");
    Require(launcher.ReadLine() == "{\"t\":\"casual\",\"reason\":\"save state\"}", "game casual");
    Require(launcher.ReadLine() == "{\"t\":\"presence\",\"text\":\"Title screen\"}", "game presence");
    launcher.Send("{\"t\":\"quiet\"}\n");
    Require(WaitFor([] { return LauncherChannel::Quiet(); }, 2000ms), "game quiet");
    LauncherChannel::Shutdown();
    SetSession("");
}

int main() {
    const std::vector<std::pair<const char*, void (*)()>> tests = {
        {"lines", TestLines},
        {"reconnect", TestReconnect},
        {"busy", TestBusy},
        {"no launcher yet", TestNoLauncherYet},
        {"write timeout", TestWriteTimeout},
        {"shutdown flush", TestShutdownFlush},
        {"game api", TestGameApi},
    };
    for (const auto& [name, test] : tests) {
        try {
            const auto started = Clock::now();
            test();
            std::cout << "  " << name << ": ok ("
                      << std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - started).count()
                      << " ms)\n";
        } catch (const std::exception& error) {
            std::cerr << "FAILED " << name << ": " << error.what() << '\n';
            return 1;
        }
    }
    std::cout << "launcher_channel_tests: ok\n";
    return 0;
}
