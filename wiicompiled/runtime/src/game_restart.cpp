#include "game_restart.h"

#include "no_avx2_exe.h"
#include "runtime_config.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <iterator>
#include <string>
#include <string_view>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif defined(__linux__) && !defined(__ANDROID__)
#include <climits>
#include <unistd.h>
#endif

namespace GameRestart {
namespace {

std::atomic<bool> g_requested{false};

#if defined(_WIN32)
// The process ID of the game that started this one with StartAgain: this one waits for it to end.
constexpr const wchar_t* kWaitVariable = L"NO100F_RESTART_AFTER";
#endif

} // namespace

bool Supported() noexcept {
#if defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__))
    return !RuntimeConfigFile::StartedByRecompLauncher();
#else
    return false;
#endif
}

void Request() noexcept { g_requested.store(true, std::memory_order_release); }

bool Requested() noexcept { return g_requested.load(std::memory_order_acquire); }

void WaitForPreviousRun() noexcept {
#if defined(_WIN32)
    wchar_t value[32] = {};
    const DWORD length = GetEnvironmentVariableW(kWaitVariable, value, static_cast<DWORD>(std::size(value)));
    if (length == 0 || length >= std::size(value)) return;
    SetEnvironmentVariableW(kWaitVariable, nullptr);  // not for the programs this game starts (ffmpeg, a next restart)
    const DWORD pid = wcstoul(value, nullptr, 10);
    if (pid == 0 || pid == GetCurrentProcessId()) return;
    if (HANDLE previous = OpenProcess(SYNCHRONIZE, FALSE, pid)) {
        // It has shut everything down already and is only leaving main(): seconds would mean it hangs, and then this
        // game starts anyway rather than never.
        WaitForSingleObject(previous, 10000);
        CloseHandle(previous);
    }
#endif
}

bool StartAgain() noexcept {
    std::fflush(stdout);
    std::fflush(stderr);
#if defined(_WIN32)
    std::wstring path(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (length == 0 || length >= path.size()) return false;
    path.resize(length);
    // The build for processors without AVX2 starts again through the normal program, which started it: the launcher looks
    // for the restarted game under that name.
    constexpr std::wstring_view kNoAvx2 = RECOMP_NO_AVX2_SUFFIX_W L".exe";
    if (path.size() > kNoAvx2.size() && path.compare(path.size() - kNoAvx2.size(), kNoAvx2.size(), kNoAvx2) == 0) {
        const std::wstring normal = path.substr(0, path.size() - kNoAvx2.size()) + L".exe";
        if (GetFileAttributesW(normal.c_str()) != INVALID_FILE_ATTRIBUTES) path = normal;
    }
    SetEnvironmentVariableW(kWaitVariable, std::to_wstring(GetCurrentProcessId()).c_str());
    std::wstring command = L"\"" + path + L"\"";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    // The game takes no options. Its folder and environment are this one's.
    if (!CreateProcessW(path.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process)) {
        SetEnvironmentVariableW(kWaitVariable, nullptr);
        return false;
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
#elif defined(__linux__) && !defined(__ANDROID__)
    char path[PATH_MAX] = {};
    const ssize_t length = readlink("/proc/self/exe", path, sizeof(path) - 1);
    if (length <= 0) return false;
    path[length] = '\0';
    char* const arguments[] = {path, nullptr};
    execv(path, arguments);  // the same process, so a launcher that follows it by ID keeps following it
    return false;
#else
    return false;
#endif
}

} // namespace GameRestart
