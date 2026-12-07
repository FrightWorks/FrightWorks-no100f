#include "discord_presence.h"

#include "discord_activity_json.h"
#include "discord_ipc.h"

#include "runtime_log.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <sstream>
#include <thread>
#include <string_view>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace DiscordPresence {
namespace {

constexpr uint32_t kHandshakeOpcode = 0;
constexpr uint32_t kFrameOpcode = 1;
constexpr size_t kMaxClientIdLength = 32;
// Discord not running: look for it again this often (10 pipe or socket names, cheap).
constexpr auto kConnectionRetryCooldown = std::chrono::seconds(10);
// Discord accepts at most 5 SET_ACTIVITY calls per 20 s; a newer activity waits for the next slot.
constexpr auto kMinSendInterval = std::chrono::seconds(5);
// While connected, read Discord's answers and notice it quitting this often.
constexpr auto kIdleWake = std::chrono::seconds(5);

bool IsClientId(std::string_view value) {
    return !value.empty() && value.size() <= kMaxClientIdLength &&
           std::all_of(value.begin(), value.end(), [](unsigned char ch) { return std::isdigit(ch) != 0; });
}

std::string BuildActivityPayload(const Activity& activity) {
#if defined(_WIN32)
    return ActivityJson::Build(activity, static_cast<int64_t>(::GetCurrentProcessId()));
#else
    return ActivityJson::Build(activity, static_cast<int64_t>(::getpid()));
#endif
}

// The game thread and the guest only hand the wanted activity to a worker thread; the worker does all the pipe I/O
// (connect, the READY wait of up to a second, writes), so a slow or missing Discord never stalls a frame. Connection
// state (connected_, handle_/fd_, lastFailedConnectionAttempt_) belongs to the worker alone.
class Client {
public:
    ~Client() { Shutdown(); }

    void Initialize(const std::string& clientId, const std::string& title) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            basicClientId_ = IsClientId(clientId) ? clientId : std::string{};
            if (!clientId.empty() && basicClientId_.empty()) {
                RT_LOG(RT_TAG_RUNTIME) << "Discord Rich Presence: invalid application ID" << std::endl;
            }
            basicActivity_ = {};
            basicActivity_.largeImageText = title;
            basicActivity_.startTimestamp = sessionStart_ = UnixSeconds();
            customClient_ = false;
            activity_ = basicActivity_;
            reconnect_ = true;
            notified_ = true;
            stop_ = false;
            if (!worker_.joinable()) {
                worker_ = std::thread([this] { Run(); });
            }
        }
        wake_.notify_all();
    }

    // The host's own activity (what the game is doing). Without a start time of its own it keeps the one set by
    // Initialize (the session's start).
    void SetBasicActivity(Activity activity) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (activity.startTimestamp == 0) activity.startTimestamp = sessionStart_;
            basicActivity_ = std::move(activity);
            if (customClient_) {
                return;
            }
            activity_ = basicActivity_;
            dirty_ = true;
            notified_ = true;
        }
        wake_.notify_all();
    }

    void SetClient(const std::string& clientId) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!IsClientId(clientId)) {
                RT_LOG(RT_TAG_RUNTIME) << "Ignoring invalid Discord client ID from /dev/dolphin" << std::endl;
                return;
            }
            if (customClient_ && clientId_ == clientId) {
                return;
            }
            customClient_ = true;
            clientId_ = clientId;
            reconnect_ = true;
            notified_ = true;
        }
        wake_.notify_all();
    }

    void SetActivity(Activity activity) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!customClient_) {
                return;
            }
            activity_ = std::move(activity);
            dirty_ = true;
            notified_ = true;
        }
        wake_.notify_all();
    }

    void Reset() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            customClient_ = false;
            clientId_.clear();
            activity_ = basicActivity_;
            reconnect_ = true;
            notified_ = true;
        }
        wake_.notify_all();
    }

    void Shutdown() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stop_ = true;
        }
        wake_.notify_all();
        if (worker_.joinable() && worker_.get_id() != std::this_thread::get_id()) {
            worker_.join();
        }
    }

private:
    static int64_t UnixSeconds() {
        return std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
    }

    void Run() {
        std::unique_lock<std::mutex> lock(mutex_);
        while (!stop_) {
            notified_ = false;
            if (reconnect_) {
                reconnect_ = false;
                Close();
                dirty_ = true;
                lastFailedConnectionAttempt_.reset();
            }
            const std::string clientId = customClient_ ? clientId_ : basicClientId_;
            const auto now = std::chrono::steady_clock::now();
            auto wakeAt = now + kIdleWake;
            if (!clientId.empty()) {
                if (connected_ || ConnectionRetryAllowed()) {
                    // A closed connection always leaves dirty_ set: a new one sends the activity again.
                    const bool wasConnected = connected_;
                    const bool sendDue = dirty_;
                    const bool sendAllowed = !lastSend_ || now - *lastSend_ >= kMinSendInterval;
                    const std::string payload = sendDue && sendAllowed ? BuildActivityPayload(activity_) : std::string{};
                    if (sendDue && sendAllowed) {
                        dirty_ = false;
                        lastSend_ = now;
                    } else if (sendDue) {
                        wakeAt = *lastSend_ + kMinSendInterval;
                    }
                    lock.unlock();
                    closedByDiscord_ = false;
                    bool ok = wasConnected ? DrainIncoming() : Handshake(clientId);
                    if (ok && !payload.empty()) {
                        ok = WriteFrame(kFrameOpcode, payload);
                    }
                    if (!ok) {
                        if (wasConnected && !closedByDiscord_) {
                            RT_LOG(RT_TAG_RUNTIME) << "Discord Rich Presence: lost the Discord app" << std::endl;
                        }
                        RecordFailedConnection();
                        Close();
                    } else if (!wasConnected) {
                        RT_LOG(RT_TAG_RUNTIME) << "Discord Rich Presence: connected" << std::endl;
                    }
                    lock.lock();
                    if (!ok) {
                        dirty_ = true;
                        wakeAt = std::chrono::steady_clock::now() + kConnectionRetryCooldown;
                    }
                } else {
                    wakeAt = *lastFailedConnectionAttempt_ + kConnectionRetryCooldown;
                }
            }
            wake_.wait_until(lock, wakeAt, [this] { return stop_ || notified_; });
        }
        lock.unlock();
        Close();
    }

    bool Handshake(const std::string& clientId) {
        if (!Connect()) {
            return false;
        }
        const std::string handshake = "{\"v\":1,\"client_id\":\"" + clientId + "\"}";
        const bool ok = WriteFrame(kHandshakeOpcode, handshake) && ReadReady();
        if (!ok && !stop_ && !closedByDiscord_ && handshakeFailuresLogged_++ < 5) {
            RT_LOG(RT_TAG_RUNTIME) << "Discord Rich Presence: handshake failed" << std::endl;
        }
        return ok;
    }

    bool WriteFrame(uint32_t opcode, std::string_view payload) {
        std::array<uint8_t, 8> header{};
        const uint32_t size = static_cast<uint32_t>(payload.size());
        for (size_t i = 0; i < 4; ++i) {
            header[i] = static_cast<uint8_t>(opcode >> (i * 8));
            header[4 + i] = static_cast<uint8_t>(size >> (i * 8));
        }
        return WriteAll(header.data(), header.size()) &&
               WriteAll(reinterpret_cast<const uint8_t*>(payload.data()), payload.size());
    }

    bool ConnectionRetryAllowed() const {
        return !lastFailedConnectionAttempt_ ||
               std::chrono::steady_clock::now() - *lastFailedConnectionAttempt_ >= kConnectionRetryCooldown;
    }

    void RecordFailedConnection() {
        lastFailedConnectionAttempt_ = std::chrono::steady_clock::now();
    }

#if defined(_WIN32)
    bool Connect() {
        if (connected_) {
            return true;
        }
        for (unsigned int index = 0; index < 10; ++index) {
#if defined(DISCORD_IPC_TEST_PIPE)
            if (index != 0) break;
            const std::string name = "\\\\.\\pipe\\frightworks-discord-ipc-test-" +
                                     std::to_string(::GetCurrentProcessId());
#else
            const std::string name = "\\\\.\\pipe\\discord-ipc-" + std::to_string(index);
#endif
            handle_ = ::CreateFileA(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                    FILE_FLAG_OVERLAPPED, nullptr);
            if (handle_ != INVALID_HANDLE_VALUE) {
                DWORD mode = PIPE_READMODE_BYTE;
                if (!::SetNamedPipeHandleState(handle_, &mode, nullptr, nullptr)) {
                    ::CloseHandle(handle_);
                    handle_ = INVALID_HANDLE_VALUE;
                    continue;
                }
                connected_ = true;
                lastFailedConnectionAttempt_.reset();
                return true;
            }
        }
        return false;
    }

    bool Transfer(bool write, void* data, DWORD size, DWORD& transferred) {
        OVERLAPPED operation{};
        operation.hEvent = ::CreateEventA(nullptr, TRUE, FALSE, nullptr);
        if (!operation.hEvent) return false;
        const BOOL started = write ? ::WriteFile(handle_, data, size, &transferred, &operation)
                                   : ::ReadFile(handle_, data, size, &transferred, &operation);
        bool ok = started != FALSE;
        if (!ok && ::GetLastError() == ERROR_IO_PENDING) {
            if (::WaitForSingleObject(operation.hEvent, 1000) == WAIT_OBJECT_0) {
                ok = ::GetOverlappedResult(handle_, &operation, &transferred, FALSE) != FALSE;
            } else {
                ::CancelIoEx(handle_, &operation);
                ::GetOverlappedResult(handle_, &operation, &transferred, TRUE);
            }
        }
        ::CloseHandle(operation.hEvent);
        return ok;
    }

    bool WriteAll(const uint8_t* data, size_t size) {
        while (size != 0) {
            if (stop_) return false;
            DWORD written = 0;
            if (!Transfer(true, const_cast<uint8_t*>(data), static_cast<DWORD>(size), written) || written == 0) {
                return false;
            }
            data += written;
            size -= written;
        }
        return true;
    }

    bool ReadAll(uint8_t* data, size_t size) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
        while (size != 0) {
            if (stop_) return false;
            if (std::chrono::steady_clock::now() >= deadline) {
                return false;
            }
            DWORD available = 0;
            if (!::PeekNamedPipe(handle_, nullptr, 0, nullptr, &available, nullptr)) {
                return false;
            }
            if (available == 0) {
                ::Sleep(10);
                continue;
            }
            DWORD read = 0;
            const DWORD requested = static_cast<DWORD>(std::min<size_t>(size, available));
            if (!Transfer(false, data, requested, read) || read == 0) {
                return false;
            }
            data += read;
            size -= read;
        }
        return true;
    }

    // Discord answers every command; read the answers so the pipe never fills. False when Discord has gone.
    bool DrainIncoming() {
        std::array<uint8_t, 4096> buffer{};
        for (;;) {
            if (stop_) return false;
            DWORD available = 0;
            if (!::PeekNamedPipe(handle_, nullptr, 0, nullptr, &available, nullptr)) {
                return false;
            }
            if (available == 0) {
                return true;
            }
            DWORD read = 0;
            const DWORD requested = static_cast<DWORD>(std::min<size_t>(buffer.size(), available));
            if (!Transfer(false, buffer.data(), requested, read) || read == 0) {
                return false;
            }
            if (!ProcessIncoming(buffer.data(), read)) return false;
        }
    }

    void Close() {
        if (handle_ != INVALID_HANDLE_VALUE) {
            ::CloseHandle(handle_);
            handle_ = INVALID_HANDLE_VALUE;
        }
        connected_ = false;
        answers_.clear();
    }

    HANDLE handle_ = INVALID_HANDLE_VALUE;
#else
    bool Connect() {
        if (connected_) {
            return true;
        }
        // Discord's socket sits in the runtime or temp folder, or under the runtime folder in a sandbox's own
        // subfolder for Flatpak and Snap builds of Discord (and Vesktop's Flatpak).
        std::vector<std::string> roots;
        if (const char* runtimeDir = std::getenv("XDG_RUNTIME_DIR"); runtimeDir && *runtimeDir) {
            const std::string runtime = runtimeDir;
            roots.push_back(runtime);
            roots.push_back(runtime + "/app/com.discordapp.Discord");
            roots.push_back(runtime + "/snap.discord");
            roots.push_back(runtime + "/.flatpak/dev.vencord.Vesktop/xdg-run");
        }
        for (const char* variable : {"TMPDIR", "TMP", "TEMP"}) {
            if (const char* tempDir = std::getenv(variable); tempDir && *tempDir) {
                roots.push_back(tempDir);
            }
        }
        roots.push_back("/tmp");
        const size_t rootCount = roots.size();
        for (size_t rootIndex = 0; rootIndex < rootCount; ++rootIndex) {
            for (unsigned int index = 0; index < 10; ++index) {
                if (stop_) return false;
                const std::string path = roots[rootIndex] + "/discord-ipc-" + std::to_string(index);
                if (path.size() >= sizeof(sockaddr_un::sun_path)) {
                    continue;
                }
                const int socketFd = ::socket(AF_UNIX, SOCK_STREAM, 0);
                if (socketFd < 0) {
                    continue;
                }
                sockaddr_un address{};
                address.sun_family = AF_UNIX;
                std::memcpy(address.sun_path, path.c_str(), path.size() + 1);
                const int flags = ::fcntl(socketFd, F_GETFL, 0);
                if (flags < 0 || ::fcntl(socketFd, F_SETFL, flags | O_NONBLOCK) < 0) {
                    ::close(socketFd);
                    continue;
                }
                int result = ::connect(socketFd, reinterpret_cast<const sockaddr*>(&address), sizeof(address));
                if (result < 0 && errno == EINPROGRESS) {
                    pollfd pending{socketFd, POLLOUT, 0};
                    result = ::poll(&pending, 1, 1000);
                    int error = 0;
                    socklen_t errorSize = sizeof(error);
                    result = result > 0 && ::getsockopt(socketFd, SOL_SOCKET, SO_ERROR, &error, &errorSize) == 0 &&
                                     error == 0 ? 0 : -1;
                }
                if (result == 0 && ::fcntl(socketFd, F_SETFL, flags) == 0) {
                    timeval timeout{};
                    timeout.tv_sec = 1;
                    if (::setsockopt(socketFd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) != 0 ||
                        ::setsockopt(socketFd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout)) != 0) {
                        ::close(socketFd);
                        continue;
                    }
#if defined(SO_NOSIGPIPE)
                    int noSigPipe = 1;
                    if (::setsockopt(socketFd, SOL_SOCKET, SO_NOSIGPIPE, &noSigPipe, sizeof(noSigPipe)) != 0) {
                        ::close(socketFd);
                        continue;
                    }
#endif
                    fd_ = socketFd;
                    connected_ = true;
                    lastFailedConnectionAttempt_.reset();
                    return true;
                }
                ::close(socketFd);
            }
        }
        return false;
    }

    bool WriteAll(const uint8_t* data, size_t size) {
        while (size != 0) {
            if (stop_) return false;
            const ssize_t written = ::send(fd_, data, size,
#if defined(MSG_NOSIGNAL)
                                           MSG_NOSIGNAL
#else
                                           0
#endif
            );
            if (written < 0 && errno == EINTR) continue;
            if (written <= 0) {
                return false;
            }
            data += written;
            size -= static_cast<size_t>(written);
        }
        return true;
    }

    bool ReadAll(uint8_t* data, size_t size) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
        while (size != 0) {
            if (stop_) return false;
            const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
                deadline - std::chrono::steady_clock::now()).count();
            if (remaining <= 0) return false;
            pollfd pending{fd_, POLLIN, 0};
            const int ready = ::poll(&pending, 1, static_cast<int>(remaining));
            if (ready < 0 && errno == EINTR) continue;
            if (ready <= 0) return false;
            const ssize_t read = ::recv(fd_, data, size, 0);
            if (read < 0 && errno == EINTR) continue;
            if (read <= 0) {
                return false;
            }
            data += read;
            size -= static_cast<size_t>(read);
        }
        return true;
    }

    // Discord answers every command; read the answers so the socket never fills. False when Discord has gone.
    bool DrainIncoming() {
        std::array<uint8_t, 4096> buffer{};
        for (;;) {
            if (stop_) return false;
            const ssize_t read = ::recv(fd_, buffer.data(), buffer.size(), MSG_DONTWAIT);
            if (read > 0) {
                if (!ProcessIncoming(buffer.data(), static_cast<size_t>(read))) return false;
                continue;
            }
            if (read < 0 && errno == EINTR) continue;
            return read < 0 && (errno == EAGAIN || errno == EWOULDBLOCK);
        }
    }

    void Close() {
        if (fd_ >= 0) {
            ::close(fd_);
            fd_ = -1;
        }
        connected_ = false;
        answers_.clear();
    }

    int fd_ = -1;
#endif

    // Discord answers a refused SET_ACTIVITY with an ERROR event and the reason ("state" length must be at least 2
    // characters long): log the first few, which would otherwise leave the status silently unchanged.
    bool ProcessIncoming(const uint8_t* data, size_t size) {
        answers_.append(reinterpret_cast<const char*>(data), size);
        Ipc::Frame frame;
        for (;;) {
            const auto result = Ipc::TakeFrame(answers_, frame);
            if (result == Ipc::DecodeResult::Incomplete) return true;
            if (result == Ipc::DecodeResult::Invalid) return false;
            if (frame.opcode == Ipc::kClose) {
                ReportClose(frame.payload);
                return false;
            }
            if (frame.opcode == Ipc::kPing && !WriteFrame(Ipc::kPong, frame.payload)) return false;
            if (frame.opcode == Ipc::kFrame && Ipc::HasEvent(frame.payload, "ERROR") && refusalsLogged_ < 5) {
                ++refusalsLogged_;
                RT_LOG(RT_TAG_RUNTIME) << "Discord Rich Presence: Discord refused the status: "
                                       << frame.payload.substr(0, 300) << std::endl;
            }
        }
    }

    // Discord closes the connection with its reason ({"code":4000,"message":"Invalid Client ID"}): log the first
    // few instead of "lost the Discord app" or "handshake failed", which would hide it.
    void ReportClose(std::string_view payload) {
        closedByDiscord_ = true;
        if (closesLogged_ < 5) {
            ++closesLogged_;
            RT_LOG(RT_TAG_RUNTIME) << "Discord Rich Presence: Discord closed the connection: "
                                   << payload.substr(0, 300) << std::endl;
        }
    }

    bool ReadReady() {
        std::array<uint8_t, 8> header{};
        if (!ReadAll(header.data(), header.size())) {
            return false;
        }
        uint32_t opcode = 0;
        uint32_t size = 0;
        for (size_t i = 0; i < 4; ++i) {
            opcode |= static_cast<uint32_t>(header[i]) << (i * 8);
            size |= static_cast<uint32_t>(header[4 + i]) << (i * 8);
        }
        if ((opcode != kFrameOpcode && opcode != Ipc::kClose) || size > Ipc::kMaxPayload) {
            return false;
        }
        std::vector<uint8_t> payload(size);
        if (!ReadAll(payload.data(), payload.size())) {
            return false;
        }
        const std::string_view json(reinterpret_cast<const char*>(payload.data()), payload.size());
        if (opcode == Ipc::kClose) {
            ReportClose(json);
            return false;
        }
        return Ipc::HasEvent(json, "READY");
    }

    // Shared with the callers, under mutex_.
    std::mutex mutex_;
    std::condition_variable wake_;
    std::thread worker_;
    std::atomic<bool> stop_{false};
    bool notified_ = false;
    bool reconnect_ = false;
    bool dirty_ = false;
    bool customClient_ = false;
    std::string basicClientId_;
    std::string clientId_;
    Activity basicActivity_;
    int64_t sessionStart_ = 0;
    Activity activity_;
    std::optional<std::chrono::steady_clock::time_point> lastSend_;

    // The worker's alone.
    bool connected_ = false;
    std::optional<std::chrono::steady_clock::time_point> lastFailedConnectionAttempt_;
    std::string answers_;      // Discord's answers not yet read to a frame's end (ProcessIncoming)
    int refusalsLogged_ = 0;
    int handshakeFailuresLogged_ = 0;
    int closesLogged_ = 0;
    bool closedByDiscord_ = false;  // this attempt ended with Discord's CLOSE frame (ReportClose logged it)
};

Client g_client;

} // namespace

void Initialize(const std::string& basicClientId, const std::string& basicTitle) {
    g_client.Initialize(basicClientId, basicTitle);
}

void SetBasicActivity(Activity activity) {
    g_client.SetBasicActivity(std::move(activity));
}

void SetClient(const std::string& clientId) {
    g_client.SetClient(clientId);
}

void SetActivity(Activity activity) {
    g_client.SetActivity(std::move(activity));
}

void Reset() {
    g_client.Reset();
}

void Shutdown() {
    g_client.Shutdown();
}

} // namespace DiscordPresence
