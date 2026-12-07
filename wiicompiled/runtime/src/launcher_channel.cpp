// The RecompLauncher achievements channel (launcher_channel.h). Written from RecompLauncher's public spec
// (elripalda/RecompAchievements docs/SPEC.md, version 1); no code from the RecompAchievements SDK. The pipe and socket
// handling follows discord_presence.cpp: overlapped pipe I/O with timeouts on Windows, a non-blocking socket without
// SIGPIPE elsewhere.

#include "launcher_channel.h"

#include "runtime_log.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>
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
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

#define LC_LOG RT_LOG(RT_TAG_RUNTIME) << "RecompLauncher channel: "

namespace LauncherChannel {
namespace {

using Clock = std::chrono::steady_clock;
using Ms = std::chrono::milliseconds;

int RemainingMs(Clock::time_point deadline) {
    const auto left = std::chrono::duration_cast<Ms>(deadline - Clock::now()).count();
    return static_cast<int>(std::clamp<long long>(left, 0, 60000));
}

// Waits for I/O happen in slices this long, so a shutdown that starts mid-write cuts the write short.
constexpr int kWaitSliceMs = 20;

// One connection to the launcher. Used by the worker thread only. hardStop: a steady-clock time (ticks) past which
// every wait gives up, whatever its own deadline (set by Shutdown to the end of the flush time).
class Transport {
public:
    explicit Transport(const std::atomic<Clock::rep>& hardStop) : hardStop_(hardStop), buffer_(64 * 1024) {}
    ~Transport() { Close(); }
    Transport(const Transport&) = delete;
    Transport& operator=(const Transport&) = delete;

#if defined(_WIN32)
    // The launcher keeps a spare pipe instance ready; when all are taken, wait for one (WaitNamedPipe returns as soon
    // as one is free) a few times. SECURITY_IDENTIFICATION: the server may learn who we are but can't act as us.
    bool Open(const std::string& path, Ms busyWait, int busyRetries, const std::atomic<bool>& abort) {
        Close();
        for (int attempt = 0;; ++attempt) {
            HANDLE handle = ::CreateFileA(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                          FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION,
                                          nullptr);
            if (handle != INVALID_HANDLE_VALUE) {
                DWORD mode = PIPE_READMODE_BYTE;
                if (::GetFileType(handle) != FILE_TYPE_PIPE ||
                    !::SetNamedPipeHandleState(handle, &mode, nullptr, nullptr)) {
                    ::CloseHandle(handle);
                    return false;
                }
                handle_ = handle;
                event_ = ::CreateEventA(nullptr, TRUE, FALSE, nullptr);
                if (!event_) {
                    Close();
                    return false;
                }
                return true;
            }
            if (::GetLastError() != ERROR_PIPE_BUSY || attempt >= busyRetries || abort) {
                return false;
            }
            ::WaitNamedPipeA(path.c_str(), static_cast<DWORD>(busyWait.count()));
        }
    }

    bool Write(std::string_view data, Clock::time_point deadline) {
        while (!data.empty()) {
            DWORD done = 0;
            const DWORD chunk = static_cast<DWORD>(std::min<size_t>(data.size(), 1u << 20));
            if (!Transfer(true, const_cast<char*>(data.data()), chunk, deadline, done) || done == 0) {
                return false;
            }
            data.remove_prefix(done);
        }
        return true;
    }

    // Appends what the launcher has sent, without waiting for more. False when the pipe is closed or broken.
    bool ReadAvailable(std::string& out) {
        for (size_t total = 0; total < (4u << 20);) {
            DWORD available = 0;
            if (!::PeekNamedPipe(handle_, nullptr, 0, nullptr, &available, nullptr)) {
                return false;
            }
            if (available == 0) {
                return true;
            }
            DWORD read = 0;
            const DWORD wanted = static_cast<DWORD>(std::min<size_t>(available, buffer_.size()));
            if (!Transfer(false, buffer_.data(), wanted, Clock::now() + Ms(100), read) || read == 0) {
                return false;
            }
            out.append(buffer_.data(), read);
            total += read;
        }
        return true;
    }

    void Close() {
        if (handle_ != INVALID_HANDLE_VALUE) {
            ::CloseHandle(handle_);
            handle_ = INVALID_HANDLE_VALUE;
        }
        if (event_) {
            ::CloseHandle(event_);
            event_ = nullptr;
        }
    }

private:
    bool Transfer(bool write, char* data, DWORD size, Clock::time_point deadline, DWORD& transferred) {
        OVERLAPPED operation{};
        operation.hEvent = event_;
        ::ResetEvent(event_);
        const BOOL started = write ? ::WriteFile(handle_, data, size, nullptr, &operation)
                                   : ::ReadFile(handle_, data, size, nullptr, &operation);
        if (!started && ::GetLastError() != ERROR_IO_PENDING) {
            return false;
        }
        if (!started) {
            DWORD waited = WAIT_TIMEOUT;
            for (int left = RemainingMs(Limit(deadline)); waited == WAIT_TIMEOUT && left > 0;
                 left = RemainingMs(Limit(deadline))) {
                waited = ::WaitForSingleObject(event_, static_cast<DWORD>(std::min(left, kWaitSliceMs)));
            }
            if (waited != WAIT_OBJECT_0) {
                ::CancelIoEx(handle_, &operation);
                ::GetOverlappedResult(handle_, &operation, &transferred, TRUE);
                return false;
            }
        }
        return ::GetOverlappedResult(handle_, &operation, &transferred, FALSE) != FALSE;
    }

    HANDLE handle_ = INVALID_HANDLE_VALUE;
    HANDLE event_ = nullptr;
#else
    // A full listen backlog shows as EAGAIN on a non-blocking connect (Linux): wait and try again a few times.
    bool Open(const std::string& path, Ms busyWait, int busyRetries, const std::atomic<bool>& abort) {
        Close();
        sockaddr_un address{};
        if (path.size() >= sizeof(address.sun_path)) {
            return false;
        }
        address.sun_family = AF_UNIX;
        std::memcpy(address.sun_path, path.c_str(), path.size() + 1);
        for (int attempt = 0;; ++attempt) {
            const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
            if (fd < 0) {
                return false;
            }
            const int flags = ::fcntl(fd, F_GETFL, 0);
            bool ok = flags >= 0 && ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0 &&
                      ::fcntl(fd, F_SETFD, FD_CLOEXEC) == 0;
#if defined(SO_NOSIGPIPE)
            int noSigPipe = 1;
            ok = ok && ::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &noSigPipe, sizeof(noSigPipe)) == 0;
#endif
            int error = 0;
            if (ok) {
                if (::connect(fd, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0) {
                    fd_ = fd;
                    return true;
                }
                error = errno;
                if (error == EINPROGRESS || error == EINTR) {
                    pollfd pending{fd, POLLOUT, 0};
                    int soError = 0;
                    socklen_t soErrorSize = sizeof(soError);
                    if (::poll(&pending, 1, static_cast<int>(busyWait.count())) > 0 &&
                        ::getsockopt(fd, SOL_SOCKET, SO_ERROR, &soError, &soErrorSize) == 0 && soError == 0) {
                        fd_ = fd;
                        return true;
                    }
                    error = soError != 0 ? soError : ETIMEDOUT;
                }
            }
            ::close(fd);
            if (!ok || (error != EAGAIN && error != EWOULDBLOCK) || attempt >= busyRetries || abort) {
                return false;
            }
            ::poll(nullptr, 0, static_cast<int>(busyWait.count()));
        }
    }

    bool Write(std::string_view data, Clock::time_point deadline) {
        while (!data.empty()) {
            const ssize_t written = ::send(fd_, data.data(), data.size(), kSendFlags);
            if (written > 0) {
                data.remove_prefix(static_cast<size_t>(written));
                continue;
            }
            if (written < 0 && errno == EINTR) continue;
            if (written < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
                const int wait = RemainingMs(Limit(deadline));
                if (wait <= 0) return false;
                pollfd pending{fd_, POLLOUT, 0};
                const int ready = ::poll(&pending, 1, std::min(wait, kWaitSliceMs));
                if (ready < 0 && errno == EINTR) continue;
                if (ready < 0 || (pending.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0) return false;
                continue;
            }
            return false;
        }
        return true;
    }

    bool ReadAvailable(std::string& out) {
        for (size_t total = 0; total < (4u << 20);) {
            const ssize_t read = ::recv(fd_, buffer_.data(), buffer_.size(), MSG_DONTWAIT);
            if (read > 0) {
                out.append(buffer_.data(), static_cast<size_t>(read));
                total += static_cast<size_t>(read);
                continue;
            }
            if (read < 0 && errno == EINTR) continue;
            return read < 0 && (errno == EAGAIN || errno == EWOULDBLOCK);
        }
        return true;
    }

    void Close() {
        if (fd_ >= 0) {
            ::close(fd_);
            fd_ = -1;
        }
    }

private:
#if defined(MSG_NOSIGNAL)
    static constexpr int kSendFlags = MSG_NOSIGNAL | MSG_DONTWAIT;
#else
    static constexpr int kSendFlags = MSG_DONTWAIT;  // SO_NOSIGPIPE is set on the socket instead
#endif
    int fd_ = -1;
#endif
    Clock::time_point Limit(Clock::time_point deadline) const {
        return std::min(deadline, Clock::time_point(Clock::duration(hardStop_.load())));
    }

    const std::atomic<Clock::rep>& hardStop_;
    std::vector<char> buffer_;
};

struct Queued {
    std::string line;
    bool casual = false;
};

}  // namespace

struct Client::Impl {
    Options options;

    // Shared with the game thread, under mutex.
    mutable std::mutex mutex;
    std::condition_variable wake;
    std::thread worker;
    bool running = false;
    bool stopRequested = false;
    Clock::time_point stopRequestedAt{};
    std::atomic<bool> stopping{false};  // stopRequested, readable without the mutex (cuts busy-pipe waits short)
    bool work = false;  // something new for the worker
    std::deque<Queued> queue;
    std::vector<std::string> casualReasons;    // reasons accepted this session (each sent once)
    std::vector<std::string> casualDelivered;  // their lines once written: sent again after hello on a new connection
    std::optional<std::string> wantedPresence;
    Stats stats;
    bool overflowLogged = false;
    std::atomic<bool> quiet{false};
    std::atomic<bool> connected{false};
    // Set by Shutdown: the end of the flush time, which cuts short a write already waiting (Transport::Limit).
    std::atomic<Clock::rep> hardStop{Clock::time_point::max().time_since_epoch().count()};

    // The worker's alone.
    Transport transport{hardStop};
    Protocol::LineSplitter splitter;
    std::string readBytes;
    bool needHello = false;
    std::optional<std::string> presenceOnConnection;  // what this connection last got
    std::optional<Clock::time_point> lastPresenceSend;
    Ms backoff{0};
    Clock::time_point nextAttempt{};
    int connectsLogged = 0;
    int invalidLogged = 0;
    bool listLogged = false;
    bool peekLogged = false;
    bool overlongLogged = false;

    // Under mutex. The caller wakes the worker when it returns true.
    bool EnqueueLocked(std::string line, bool casual) {
        if (!running || stopRequested) {
            return false;
        }
        if (queue.size() >= options.queueLimit) {
            ++stats.dropped;
            if (!overflowLogged) {
                overflowLogged = true;
                LC_LOG << "queue full, dropping lines until the launcher reads again" << std::endl;
            }
            return false;
        }
        queue.push_back({std::move(line), casual});
        work = true;
        return true;
    }

    bool Enqueue(std::string line) {
        bool queued = false;
        {
            std::lock_guard<std::mutex> lock(mutex);
            queued = EnqueueLocked(std::move(line), false);
        }
        if (queued) wake.notify_all();
        return queued;
    }

    void ScheduleRetry() {
        nextAttempt = Clock::now() + backoff;
        backoff = std::min<Ms>(backoff * 2, options.maxBackoff);
    }

    void OnConnected() {
        connected = true;
        quiet = false;
        ++stats.connects;
        needHello = true;
        backoff = options.firstBackoff;
        splitter.Reset();
        presenceOnConnection.reset();
        if (connectsLogged < 5) {
            ++connectsLogged;
            LC_LOG << (stats.connects == 1 ? "connected" : "connected again") << std::endl;
        }
    }

    void OnDisconnected() {
        transport.Close();
        connected = false;
        quiet = false;
        ++stats.disconnects;
        if (!stopping && stats.disconnects <= 5) {
            LC_LOG << "lost the launcher, will reconnect" << std::endl;
        }
        ScheduleRetry();
    }

    // Writes one whole line with the mutex released. Its deadline is the write timeout, cut to the flush deadline.
    bool WriteLine(std::unique_lock<std::mutex>& lock, const std::string& line,
                   const std::optional<Clock::time_point>& flushDeadline) {
        auto deadline = Clock::now() + options.writeTimeout;
        if (flushDeadline) deadline = std::min(deadline, *flushDeadline);
        lock.unlock();
        const bool ok = transport.Write(line, deadline);
        lock.lock();
        if (ok) ++stats.linesSent;
        return ok;
    }

    void HandleLine(std::string_view line, uint64_t& invalid) {
        switch (Protocol::Classify(line)) {
        case Protocol::Inbound::Quiet:
            quiet = true;
            break;
        case Protocol::Inbound::List:
            if (!listLogged) {
                listLogged = true;
                LC_LOG << "the launcher sent a rules list; this game reports events only, ignoring it" << std::endl;
            }
            break;
        case Protocol::Inbound::Peek:
            if (!peekLogged) {
                peekLogged = true;
                LC_LOG << "the launcher asked to read memory; not offered by this game, ignoring it" << std::endl;
            }
            break;
        case Protocol::Inbound::Unknown:
            break;
        case Protocol::Inbound::Invalid:
            ++invalid;
            if (invalidLogged < 3) {
                ++invalidLogged;
                LC_LOG << "ignoring a line from the launcher that isn't a message" << std::endl;
            }
            break;
        }
    }

    // One round on a live connection: hello (and the casual reasons) when new, the queue, the presence, then the
    // launcher's lines. False when the connection is gone. While flushing, presence waits and reading is skipped.
    bool Pump(std::unique_lock<std::mutex>& lock, const std::optional<Clock::time_point>& flushDeadline,
              std::optional<Clock::time_point>& presenceDue) {
        if (needHello) {
            if (!WriteLine(lock, Protocol::HelloLine(options.hello), flushDeadline)) return false;
            needHello = false;
            for (size_t i = 0; i < casualDelivered.size(); ++i) {
                const std::string line = casualDelivered[i];
                if (!WriteLine(lock, line, flushDeadline)) return false;
            }
        }
        while (!queue.empty()) {
            if (flushDeadline && Clock::now() >= *flushDeadline) return true;
            // Only this thread removes lines, so the front stays the same while the mutex is released.
            const Queued item = queue.front();
            if (!WriteLine(lock, item.line, flushDeadline)) return false;
            queue.pop_front();
            if (item.casual) casualDelivered.push_back(item.line);
        }
        if (flushDeadline) return true;
        if (wantedPresence && wantedPresence != presenceOnConnection) {
            const auto now = Clock::now();
            if (!lastPresenceSend || now - *lastPresenceSend >= options.presenceInterval) {
                const std::string text = *wantedPresence;
                if (!WriteLine(lock, Protocol::PresenceLine(text), flushDeadline)) return false;
                presenceOnConnection = text;
                lastPresenceSend = Clock::now();
            } else {
                presenceDue = *lastPresenceSend + options.presenceInterval;
            }
        }
        lock.unlock();
        readBytes.clear();
        const bool open = transport.ReadAvailable(readBytes);
        uint64_t invalid = 0;
        const size_t overlongBefore = splitter.dropped();
        splitter.Feed(readBytes.data(), readBytes.size(), [&](std::string_view line) { HandleLine(line, invalid); });
        const size_t overlong = splitter.dropped() - overlongBefore;
        lock.lock();
        stats.invalidInbound += invalid;
        stats.overlongInbound += overlong;
        if (overlong != 0 && !overlongLogged) {
            overlongLogged = true;
            LC_LOG << "skipped a line from the launcher longer than " << Protocol::kMaxInboundLine << " bytes"
                   << std::endl;
        }
        return open;
    }

    void Run() {
        std::unique_lock<std::mutex> lock(mutex);
        std::optional<Clock::time_point> flushDeadline;
        bool lastConnectTried = false;
        for (;;) {
            work = false;
            if (stopRequested && !flushDeadline) flushDeadline = stopRequestedAt + options.shutdownFlush;
            if (flushDeadline && Clock::now() >= *flushDeadline) break;
            if (!connected) {
                // While shutting down, one more try, only if there is something to deliver.
                const bool tryNow = flushDeadline ? !lastConnectTried && !queue.empty() : Clock::now() >= nextAttempt;
                if (flushDeadline) {
                    if (!tryNow) break;
                    lastConnectTried = true;
                }
                if (tryNow) {
                    lock.unlock();
                    const bool ok = transport.Open(options.address, options.busyWait, options.busyRetries, stopping);
                    lock.lock();
                    if (ok) {
                        OnConnected();
                    } else {
                        ScheduleRetry();
                    }
                }
            }
            std::optional<Clock::time_point> presenceDue;
            if (connected && !Pump(lock, flushDeadline, presenceDue)) {
                OnDisconnected();
            }
            if (flushDeadline && (!connected || (queue.empty() && !needHello))) {
                break;
            }
            auto wakeAt = connected ? Clock::now() + options.readPoll : nextAttempt;
            if (presenceDue) wakeAt = std::min(wakeAt, *presenceDue);
            if (flushDeadline) wakeAt = std::min(wakeAt, *flushDeadline);
            wake.wait_until(lock, wakeAt, [this] { return work || stopRequested; });
        }
        lock.unlock();
        transport.Close();
        lock.lock();
        connected = false;
        quiet = false;
    }
};

Client::Client() : impl_(std::make_unique<Impl>()) {}

Client::~Client() { Shutdown(); }

bool Client::Start(Options options) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (impl_->running || impl_->stopRequested || options.address.empty()) {
        return false;
    }
    impl_->options = std::move(options);
    impl_->backoff = impl_->options.firstBackoff;
    impl_->nextAttempt = Clock::now();
    impl_->running = true;
    impl_->worker = std::thread([impl = impl_.get()] { impl->Run(); });
    return true;
}

bool Client::Event(std::string_view name, uint64_t frame) {
    if (name.empty() || name.size() > Protocol::kMaxNameBytes) {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        ++impl_->stats.dropped;
        return false;
    }
    return impl_->Enqueue(Protocol::EventLine(name, frame));
}

bool Client::SaveLoaded(uint64_t frame) {
    return impl_->Enqueue(Protocol::SaveLoadedLine(frame));
}

bool Client::Casual(std::string_view reason) {
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        if (reason.empty() || reason.size() > Protocol::kMaxCasualBytes) {
            ++impl_->stats.dropped;
            return false;
        }
        auto& reasons = impl_->casualReasons;
        if (impl_->running && !impl_->stopRequested &&
            std::find(reasons.begin(), reasons.end(), reason) != reasons.end()) {
            return true;
        }
        if (!impl_->EnqueueLocked(Protocol::CasualLine(reason), true)) {
            return false;
        }
        reasons.emplace_back(reason);
    }
    impl_->wake.notify_all();
    return true;
}

void Client::Presence(std::string_view text) {
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        if (!impl_->running || impl_->stopRequested || impl_->wantedPresence == text) {
            return;
        }
        impl_->wantedPresence = std::string(text);
        impl_->work = true;
    }
    impl_->wake.notify_all();
}

bool Client::Quiet() const { return impl_->quiet; }

bool Client::Connected() const { return impl_->connected; }

bool Client::Running() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->running && !impl_->stopRequested;
}

Stats Client::GetStats() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->stats;
}

void Client::Shutdown() {
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        if (!impl_->running) {
            return;
        }
        impl_->stopRequested = true;
        impl_->stopRequestedAt = Clock::now();
        impl_->stopping = true;
        impl_->hardStop = (impl_->stopRequestedAt + impl_->options.shutdownFlush).time_since_epoch().count();
    }
    impl_->wake.notify_all();
    if (impl_->worker.joinable() && impl_->worker.get_id() != std::this_thread::get_id()) {
        impl_->worker.join();
    }
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->running = false;
}

// ---- For the game -----------------------------------------------------------------------------------------------

namespace {
Client& Instance() {
    static Client client;
    return client;
}
}  // namespace

bool Start(std::string_view gameId, std::string_view version) {
    const char* value = std::getenv(kSessionVariable);
    if (!value || !*value) {
        return false;
    }
#if defined(_WIN32)
    const auto address = Protocol::ParseSessionAddress(value, Protocol::AddressRules::WindowsPipe);
#else
    const auto address =
        Protocol::ParseSessionAddress(value, Protocol::AddressRules::UnixSocket, sizeof(sockaddr_un::sun_path));
#endif
    if (address.kind != Protocol::SessionAddress::Kind::Valid) {
        LC_LOG << kSessionVariable << " refused (" << address.why << "); achievements are not reported" << std::endl;
        return false;
    }
    Options options;
    options.address = address.path;
    options.hello.sdk = kSdkName;
    options.hello.console = kConsole;
    options.hello.memory = 0;
    options.hello.game = std::string(gameId);
    options.hello.version = std::string(version);
    return Instance().Start(std::move(options));
}

void Event(std::string_view name, uint64_t frame) { Instance().Event(name, frame); }
void SaveLoaded(uint64_t frame) { Instance().SaveLoaded(frame); }
void Casual(std::string_view reason) { Instance().Casual(reason); }
void Presence(std::string_view text) { Instance().Presence(text); }
bool Quiet() { return Instance().Quiet(); }
void Shutdown() { Instance().Shutdown(); }

}  // namespace LauncherChannel

#undef LC_LOG  // unity builds: keep the macro out of the files after this one
