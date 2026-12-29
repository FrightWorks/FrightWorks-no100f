// Host ISA guard. Every other product target builds with -march=x86-64-v3 (or -v2, the build for older
// processors: RECOMP_X86_64_LEVEL), so a processor below that would otherwise die on an
// illegal-instruction fault with no explanation. This TU alone skips that flag (own CMake object library, excluded from unity
// build/PCH) and runs from a priority-101 C initializer, ahead of every C++ dynamic initializer
// and thus the first code that could need those instructions. Keep it free of anything that could pull in
// vectorized code: no iostreams, no std::string, no runtime-wide headers.
//
// The x86-64-v3 build doesn't give up at once on an older processor: a release has the x86-64-v2 build beside it
// (no_avx2_exe.h), and this check starts that one instead. The message is for when that one is missing, and the v2 build
// has its own for a processor that is too old for it as well.
//
// x86-64-v3 is an x86-specific optional-feature baseline (AVX2/BMI2/FMA and friends are not
// guaranteed present on every x86_64 chip); nothing here applies on AArch64, where ASIMD/NEON is
// mandatory in the base architecture and PublicProducts.cmake never applies an -march=x86-64-v3
// equivalent flag to begin with. That branch below is a no-op stub, not a port of this check.

#if defined(__x86_64__)

#include "../include/no_avx2_exe.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>

#include <cpuid.h>
#if defined(_WIN32)
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace {

void HostCpuId(unsigned leaf, unsigned subleaf, unsigned regs[4]) {
    unsigned eax = 0, ebx = 0, ecx = 0, edx = 0;
    __cpuid_count(leaf, subleaf, eax, ebx, ecx, edx);
    regs[0] = eax;
    regs[1] = ebx;
    regs[2] = ecx;
    regs[3] = edx;
}

unsigned HostCpuIdMaxLeaf(unsigned base) {
    unsigned regs[4] = {0, 0, 0, 0};
    HostCpuId(base, 0, regs);
    return regs[0];
}

// XGETBV through inline assembly rather than the _xgetbv intrinsic: the GNU
// driver gates that intrinsic behind -mxsave, which this file is specifically
// compiled without. Only reachable once CPUID has reported OSXSAVE.
uint64_t ReadXcr0() {
    unsigned eax = 0, edx = 0;
    __asm__ __volatile__("xgetbv" : "=a"(eax), "=d"(edx) : "c"(0));
    return (static_cast<uint64_t>(edx) << 32) | eax;
}

struct CpuFeature {
    const char* name;
    unsigned leaf;
    unsigned subleaf;
    unsigned reg;  // index into the eax/ebx/ecx/edx array filled by HostCpuId
    unsigned bit;
    bool isOsXsave;
};

#if RECOMP_X86_64_LEVEL >= 3
#define RECOMP_X86_64_LEVEL_NAME "x86-64-v3"
#else
#define RECOMP_X86_64_LEVEL_NAME "x86-64-v2"
#endif

// Everything the build's level implies; x86-64-v3 includes all of x86-64-v2. Spelled out so
// the error message can name the exact instruction sets the machine lacks
// rather than only "AVX2", which is merely the best known member of the set.
constexpr CpuFeature kRequiredFeatures[] = {
    {"SSE3", 1, 0, 2, 0, false},
    {"SSSE3", 1, 0, 2, 9, false},
    {"CMPXCHG16B", 1, 0, 2, 13, false},
    {"SSE4.1", 1, 0, 2, 19, false},
    {"SSE4.2", 1, 0, 2, 20, false},
    {"POPCNT", 1, 0, 2, 23, false},
    {"LAHF-SAHF", 0x80000001u, 0, 2, 0, false},
#if RECOMP_X86_64_LEVEL >= 3
    {"FMA", 1, 0, 2, 12, false},
    {"MOVBE", 1, 0, 2, 22, false},
    {"OSXSAVE", 1, 0, 2, 27, true},
    {"AVX", 1, 0, 2, 28, false},
    {"F16C", 1, 0, 2, 29, false},
    {"BMI1", 7, 0, 1, 3, false},
    {"AVX2", 7, 0, 1, 5, false},
    {"BMI2", 7, 0, 1, 8, false},
    {"LZCNT", 0x80000001u, 0, 2, 5, false},
#endif
};

// Fixed-capacity text accumulation: no allocation, no exceptions, nothing that
// could route through code this file is trying to stay ahead of.
struct TextBuffer {
    char data[1024] = {};
    size_t used = 0;

    void Append(const char* text) {
        if (text == nullptr) {
            return;
        }
        while (*text != '\0' && used + 1 < sizeof(data)) {
            data[used++] = *text++;
        }
        data[used] = '\0';
    }
};

// True when the host can run this build. Otherwise `missing` holds the absent
// feature names, comma separated.
bool CollectMissingBaselineFeatures(TextBuffer& missing) {
    const unsigned maxBasic = HostCpuIdMaxLeaf(0);
    const unsigned maxExtended = HostCpuIdMaxLeaf(0x80000000u);

    bool ok = true;
    bool haveOsXsave = false;

    for (const CpuFeature& feature : kRequiredFeatures) {
        const bool leafAvailable = (feature.leaf & 0x80000000u) != 0
                                       ? feature.leaf <= maxExtended
                                       : feature.leaf <= maxBasic;

        bool present = false;
        if (leafAvailable) {
            unsigned regs[4] = {0, 0, 0, 0};
            HostCpuId(feature.leaf, feature.subleaf, regs);
            present = (regs[feature.reg] & (1u << feature.bit)) != 0;
        }

        if (present) {
            haveOsXsave = haveOsXsave || feature.isOsXsave;
            continue;
        }

        if (!ok) {
            missing.Append(", ");
        }
        missing.Append(feature.name);
        ok = false;
    }

    // CPUID reporting AVX is not sufficient: the OS also has to have enabled
    // XMM and YMM state saving or every VEX-encoded instruction faults. This is
    // the same guard a compiler's own runtime feature dispatch applies.
    if (ok && haveOsXsave) {
        constexpr uint64_t kXmmAndYmmState = 0x6u;
        if ((ReadXcr0() & kXmmAndYmmState) != kXmmAndYmmState) {
            missing.Append("operating system support for AVX register state (XCR0 YMM bits)");
            ok = false;
        }
    }

    return ok;
}

// stdio is NOT usable from a .CRT$XIC initializer - the UCRT has not stood it
// up yet, and fprintf(stderr, ...) faults there. Verified on this toolchain:
// WriteFile on the raw standard-error handle and MessageBoxA both work, printf
// does not. Anything added to this reporting path has to respect that.
//
// The POSIX path runs from an __attribute__((constructor)) instead, ahead of libc's own startup
// guarantees; ::write() on the raw fd is the same kind of allocation-free, libc-init-independent
// primitive as WriteFile is on Windows, so the same restriction is honored here.
void WriteStdErrEarly(const char* text) {
#if defined(_WIN32)
    const HANDLE handle = ::GetStdHandle(STD_ERROR_HANDLE);
    if (handle == nullptr || handle == INVALID_HANDLE_VALUE) {
        return;
    }
    size_t length = 0;
    while (text[length] != '\0') {
        ++length;
    }
    DWORD written = 0;
    ::WriteFile(handle, text, static_cast<DWORD>(length), &written, nullptr);
#else
    size_t length = 0;
    while (text[length] != '\0') {
        ++length;
    }
    (void)::write(STDERR_FILENO, text, length);
#endif
}

#if RECOMP_X86_64_LEVEL >= 3
#if defined(_WIN32)

// NO100F_NO_AVX2=1 takes the path of a processor without AVX2 on any processor (docs/testing.md).
bool NoAvx2Forced() {
    wchar_t value[4] = {};
    return ::GetEnvironmentVariableW(L"NO100F_NO_AVX2", value, 4) == 1 && value[0] == L'1';
}

// Runs the build for processors without AVX2 in this one's place, and ends with its exit code. Returns only when it
// couldn't be started. This process stays until the game ends: whoever started it (a launcher, RecompLauncher, a test)
// follows this process, looks for this name, and ends the game by ending it.
void RunNoAvx2Build() {
    static wchar_t path[32768];
    constexpr DWORD kCapacity = 32768;
    constexpr wchar_t kEnding[] = RECOMP_NO_AVX2_SUFFIX_W L".exe";
    constexpr DWORD kEndingLength = sizeof(kEnding) / sizeof(wchar_t) - 1;
    DWORD length = ::GetModuleFileNameW(nullptr, path, kCapacity);
    if (length == 0 || length >= kCapacity) {
        return;
    }
    for (DWORD i = length; i > 0 && path[i - 1] != L'\\' && path[i - 1] != L'/'; --i) {
        if (path[i - 1] == L'.') {
            length = i - 1;
            break;
        }
    }
    if (length + kEndingLength >= kCapacity) {
        return;
    }
    for (DWORD i = 0; i <= kEndingLength; ++i) {
        path[length + i] = kEnding[i];
    }

    // The game ends with this process however that ends, but the programs the game itself starts (F10's restart, a
    // folder window) are not held.
    const HANDLE job = ::CreateJobObjectW(nullptr, nullptr);
    if (job != nullptr) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {};
        limits.BasicLimitInformation.LimitFlags =
            JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_SILENT_BREAKAWAY_OK;
        ::SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
    }

    // Started the way this one was (window state, shortcut), with its output going where this one's goes.
    STARTUPINFOW startup = {};
    ::GetStartupInfoW(&startup);
    startup.cb = sizeof(startup);
    startup.lpReserved = nullptr;
    startup.cbReserved2 = 0;
    startup.lpReserved2 = nullptr;
    // The hotkey and the monitor (0x400, undocumented) come in the fields the handles need.
    startup.dwFlags = (startup.dwFlags & ~(STARTF_USEHOTKEY | 0x400u)) | STARTF_USESTDHANDLES;
    startup.hStdInput = ::GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = ::GetStdHandle(STD_OUTPUT_HANDLE);
    startup.hStdError = ::GetStdHandle(STD_ERROR_HANDLE);

    PROCESS_INFORMATION game = {};
    if (!::CreateProcessW(path, ::GetCommandLineW(), nullptr, nullptr, TRUE, CREATE_SUSPENDED, nullptr, nullptr,
                          &startup, &game)) {
        return;
    }
    if (job != nullptr) {
        ::AssignProcessToJobObject(job, game.hProcess);
    }
    // This process was started by the player and may take the foreground; the game's window is the other one's.
    ::AllowSetForegroundWindow(game.dwProcessId);
    ::ResumeThread(game.hThread);
    ::CloseHandle(game.hThread);
    ::WaitForSingleObject(game.hProcess, INFINITE);
    DWORD code = 1;
    ::GetExitCodeProcess(game.hProcess, &code);
    ::ExitProcess(code);
}

#elif defined(__linux__)

bool NoAvx2Forced(char** environment) {
    constexpr char kSwitch[] = "NO100F_NO_AVX2=1";
    for (; environment != nullptr && *environment != nullptr; ++environment) {
        size_t i = 0;
        while (i < sizeof(kSwitch) && (*environment)[i] == kSwitch[i]) {
            ++i;
        }
        if (i == sizeof(kSwitch)) {  // the terminator matched as well
            return true;
        }
    }
    return false;
}

// Becomes the build for processors without AVX2: the same process, so whoever started this one keeps following the game.
// Returns only when it couldn't be started.
void RunNoAvx2Build(char** arguments, char** environment) {
    static char path[4096];
    constexpr char kEnding[] = RECOMP_NO_AVX2_SUFFIX;
    const ssize_t length = ::readlink("/proc/self/exe", path, sizeof(path));
    if (length <= 0 || static_cast<size_t>(length) + sizeof(kEnding) > sizeof(path)) {
        return;
    }
    for (size_t i = 0; i < sizeof(kEnding); ++i) {
        path[length + i] = kEnding[i];
    }
    ::execve(path, arguments, environment);
}

#endif
#endif  // RECOMP_X86_64_LEVEL >= 3

[[noreturn]] void ReportUnsupportedCpu(const char* missing) {
    TextBuffer message;
    message.Append(
#if RECOMP_X86_64_LEVEL >= 3
        "This build needs a processor that supports AVX2 and the rest of the "
#else
        "This build needs a processor that supports SSE4.2 and the rest of the "
#endif
        RECOMP_X86_64_LEVEL_NAME " instruction set.\n\nMissing on this machine: ");
    message.Append(missing);
    message.Append(
#if RECOMP_X86_64_LEVEL >= 3
        "\n\nx86-64-v3 covers Intel Core processors from Haswell (4th "
        "generation, 2013) onward and AMD processors from Excavator (2015) onward.\n\n"
        "The game for older processors, the file ending in " RECOMP_NO_AVX2_SUFFIX " beside this one, is missing or "
        "could not be started. Download the game again to get it back.");
#else
        "\n\nx86-64-v2 covers Intel Core processors from Nehalem (1st "
        "generation, 2008) onward and AMD processors from Bulldozer (2011) onward.");
#endif

    // The tag matches RT_TAG_RUNTIME in runtime_log.h. It is spelled out here
    // because this translation unit must not include runtime-wide headers (see
    // the file comment): runtime_log.h pulls in <iostream> and memory.h, and
    // this code runs before any C++ dynamic initializer.
    WriteStdErrEarly("[runtime] ");
    WriteStdErrEarly(message.data);
    WriteStdErrEarly("\n");

#if defined(_WIN32)
    ::MessageBoxA(nullptr, message.data, "WiiCompiled - Unsupported Processor",
                  MB_OK | MB_ICONERROR | MB_SETFOREGROUND | MB_TASKMODAL);
    // Leave through the OS rather than exit(): the C++ dynamic initializers
    // have not run yet, so there is no constructed program state to unwind and
    // the teardown path itself lives in AVX2 translation units.
    ::ExitProcess(1u);
#else
    // Same reasoning as the Windows path above: no C++ dynamic initializer has run yet, so
    // _exit() (skips atexit/global destructors, unlike exit()) is the correct way out.
    ::_exit(1);
#endif
}

}  // namespace

// Priorities 0-100 are reserved for the implementation; 101 is the earliest a
// user constructor can request, which puts this ahead of every default-priority
// constructor in the image.
#if defined(__linux__)
// glibc passes a program's constructors main()'s arguments.
__attribute__((constructor(101))) static void RecompHostCpuBaselineCtor(int, char** arguments, char** environment) {
#else
__attribute__((constructor(101))) static void RecompHostCpuBaselineCtor() {
#endif
    TextBuffer missing;
    const bool supported = CollectMissingBaselineFeatures(missing);
#if RECOMP_X86_64_LEVEL >= 3 && defined(_WIN32)
    if (!supported || NoAvx2Forced()) {
        RunNoAvx2Build();
    }
#elif RECOMP_X86_64_LEVEL >= 3 && defined(__linux__)
    if (!supported || NoAvx2Forced(environment)) {
        RunNoAvx2Build(arguments, environment);
    }
#elif defined(__linux__)
    (void)arguments;
    (void)environment;
#endif
    if (!supported) {
        ReportUnsupportedCpu(missing.data);
    }
}

#endif  // defined(__x86_64__)
