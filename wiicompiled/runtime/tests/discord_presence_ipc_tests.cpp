#include "discord_ipc.h"
#include "discord_presence.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>

using namespace std::chrono_literals;
using namespace DiscordPresence;

static void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

class MockPipe {
public:
    MockPipe() {
        const std::string name = "\\\\.\\pipe\\frightworks-discord-ipc-test-" + std::to_string(GetCurrentProcessId());
        pipe_ = CreateNamedPipeA(name.c_str(), PIPE_ACCESS_DUPLEX,
                                 PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_NOWAIT, 1, 65536, 65536, 0, nullptr);
        Require(pipe_ != INVALID_HANDLE_VALUE, "create mock pipe");
    }
    ~MockPipe() { CloseHandle(pipe_); }

    void Connect() {
        const auto deadline = std::chrono::steady_clock::now() + 20s;
        while (std::chrono::steady_clock::now() < deadline) {
            if (ConnectNamedPipe(pipe_, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED) return;
            std::this_thread::sleep_for(10ms);
        }
        throw std::runtime_error("client did not connect");
    }

    Ipc::Frame Read() {
        const auto deadline = std::chrono::steady_clock::now() + 8s;
        while (std::chrono::steady_clock::now() < deadline) {
            Ipc::Frame frame;
            const auto result = Ipc::TakeFrame(bytes_, frame);
            Require(result != Ipc::DecodeResult::Invalid, "invalid client frame");
            if (result == Ipc::DecodeResult::Complete) return frame;
            char buffer[4096];
            DWORD count = 0;
            if (ReadFile(pipe_, buffer, sizeof(buffer), &count, nullptr) && count) bytes_.append(buffer, count);
            else std::this_thread::sleep_for(10ms);
        }
        throw std::runtime_error("client frame timed out");
    }

    void Send(uint32_t opcode, const std::string& payload) {
        std::string bytes(8, '\0');
        for (size_t i = 0; i < 4; ++i) {
            bytes[i] = static_cast<char>(opcode >> (i * 8));
            bytes[i + 4] = static_cast<char>(payload.size() >> (i * 8));
        }
        bytes += payload;
        DWORD written = 0;
        Require(WriteFile(pipe_, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) &&
                written == bytes.size(), "write mock frame");
    }

private:
    HANDLE pipe_ = INVALID_HANDLE_VALUE;
    std::string bytes_;
};

int main() {
    try {
        Initialize("123456789", "FrightWorks");
        std::this_thread::sleep_for(200ms); // first attempt has no server
        {
            MockPipe pipe;
            pipe.Connect();
            auto handshake = pipe.Read();
            Require(handshake.opcode == 0 && handshake.payload.find("\"client_id\":\"123456789\"") != std::string::npos,
                    "handshake");
            pipe.Send(Ipc::kFrame, "{\"evt\" : \"READY\"}");
            auto activity = pipe.Read();
            Require(activity.opcode == Ipc::kFrame && activity.payload.find("SET_ACTIVITY") != std::string::npos,
                    "initial activity");
            pipe.Send(Ipc::kPing, "heartbeat");
            auto pong = pipe.Read();
            Require(pong.opcode == Ipc::kPong && pong.payload == "heartbeat", "heartbeat response");
            Activity updated;
            updated.details = "In the main menu";
            SetBasicActivity(updated);
            Require(pipe.Read().payload.find("In the main menu") != std::string::npos, "updated activity");
            pipe.Send(Ipc::kClose, "{}");
        }
        {
            MockPipe pipe;
            pipe.Connect();
            Require(pipe.Read().opcode == 0, "reconnect handshake");
            pipe.Send(Ipc::kFrame, "{\"evt\":\"READY\"}");
            Require(pipe.Read().payload.find("In the main menu") != std::string::npos, "resend after reconnect");
        }
        Shutdown();
        {
            MockPipe pipe;
            Initialize("123456789", "FrightWorks");
            pipe.Connect();
            Require(pipe.Read().opcode == 0, "shutdown handshake");
            const auto started = std::chrono::steady_clock::now();
            Shutdown();
            Require(std::chrono::steady_clock::now() - started < 2s, "shutdown with stalled handshake");
        }
    } catch (const std::exception& error) {
        Shutdown();
        std::cerr << "FAILED: " << error.what() << '\n';
        return 1;
    }
    std::cout << "discord_presence_ipc_tests: ok\n";
    return 0;
}
