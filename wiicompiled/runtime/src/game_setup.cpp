#include "game_setup.h"

#include "aurora_events.h"
#include "game_folder.h"
#include "game_restart.h"
#include "hle_stubs.h"
#include "launcher_helper.h"
#include "runtime_config.h"
#include "runtime_log.h"
#include "settings_overlay.h"

#include <SDL3/SDL_dialog.h>
#include <SDL3/SDL_process.h>
#include <SDL3/SDL_timer.h>
#include <SDL3/SDL_video.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

extern std::atomic_bool g_auroraFrameActive;  // hle/vi.cpp

namespace GameSetup {
namespace {

// Which dialog answered (its userdata).
enum class Pick { Image, Folder, Extras };
constexpr Pick kPicks[] = {Pick::Image, Pick::Folder, Pick::Extras};

struct Shared {
    std::mutex mutex;
    State state;
    std::optional<std::pair<Pick, std::string>> picked;  // from the dialog's thread, taken by Run
    bool removeExtras = false;                            // asked for, taken by Run
    bool back = false;                                    // Back to the game
    SDL_Process* job = nullptr;                           // the launcher program at work
};

// Never freed: a job's thread may still be finishing while the game exits.
Shared& S() {
    static Shared* shared = new Shared;
    return *shared;
}

std::filesystem::path DiscPageMarker() { return RuntimeConfigFile::ApplicationDataDirectory() / "open-disc-page"; }

// The dialog's answer, on whichever thread the system gives it.
void SDLCALL Picked(void* userdata, const char* const* files, int) {
    const Pick pick = *static_cast<const Pick*>(userdata);
    std::lock_guard lock(S().mutex);
    S().state.choosing = false;
    if (files == nullptr) {
        S().state.last = pick == Pick::Extras ? State::Job::Extras : State::Job::Disc;
        S().state.error = std::string("The ") + (pick == Pick::Folder ? "folder" : "file") + " dialog couldn't open: " +
                          SDL_GetError();
        return;
    }
    if (files[0] == nullptr) return;  // cancelled
    S().picked.emplace(pick, std::string(files[0]));
}

// SDL's dialogs belong to the thread that owns the window (aurora's window owner on Windows).
void ShowDialog(Pick pick) {
    {
        std::lock_guard lock(S().mutex);
        if (S().state.choosing || S().state.working() || S().state.ready) return;
        S().state.choosing = true;
    }
    aurora::window_owner::submit([pick] {
        SDL_Window* window = SDL_GetKeyboardFocus();
        if (window == nullptr) {
            int count = 0;
            if (SDL_Window** windows = SDL_GetWindows(&count)) {
                if (count > 0) window = windows[0];
                SDL_free(windows);
            }
        }
        static const SDL_DialogFileFilter kGameCube[] = {{"GameCube disc images (*.iso, *.gcm, *.ciso)", "iso;gcm;ciso"},
                                                         {"All files", "*"}};
        static const SDL_DialogFileFilter kExtras[] = {{"PS2 and Xbox disc images (*.iso)", "iso"}, {"All files", "*"}};
        void* tag = const_cast<Pick*>(&kPicks[static_cast<int>(pick)]);
        switch (pick) {
        case Pick::Folder: SDL_ShowOpenFolderDialog(&Picked, tag, window, nullptr, false); break;
        case Pick::Image: SDL_ShowOpenFileDialog(&Picked, tag, window, kGameCube, 2, nullptr, false); break;
        case Pick::Extras: SDL_ShowOpenFileDialog(&Picked, tag, window, kExtras, 2, nullptr, false); break;
        }
    });
}

// Runs a launcher program job: its "progress <0..1> <text>" lines go to the state; any other line it prints is kept
// (without an "error " or "note " in front), the last for an error. Its exit code, or -1 when it didn't start.
int RunJob(const std::vector<std::string>& args, std::string& said, std::string* note = nullptr) {
    const auto process = [](SDL_Process* running) {
        std::lock_guard lock(S().mutex);
        S().job = running;
    };
    return LauncherHelper::Run(args, false, process, [&](const std::string& text) {
        if (text.rfind("progress ", 0) == 0) {
            const size_t space = text.find(' ', 9);
            std::lock_guard lock(S().mutex);
            S().state.fraction = std::clamp(static_cast<float>(std::atof(text.substr(9, space - 9).c_str())), 0.0f, 1.0f);
            S().state.progress = space == std::string::npos ? std::string() : text.substr(space + 1);
        } else if (note != nullptr && text.rfind("note ", 0) == 0) {
            *note = text.substr(5);
        } else if (!text.empty()) {
            said = text.rfind("error ", 0) == 0 ? text.substr(6) : text;
        }
    });
}

std::string UserData() { return RuntimeConfigFile::PathToUtf8(RuntimeConfigFile::ApplicationDataDirectory()); }

// The extras now (launcher/ExtrasJobs.cs, status).
void CountExtras() {
    std::string said;
    int counts[3] = {-1, -1, -1};
    const int code = LauncherHelper::Run({"--extras", "status", UserData()}, false, {}, [&](const std::string& text) {
        if (text.rfind("extras ", 0) == 0) std::sscanf(text.c_str() + 7, "%d %d %d", &counts[0], &counts[1], &counts[2]);
    });
    std::lock_guard lock(S().mutex);
    if (code != 0) return;
    S().state.cutscenes = counts[0];
    S().state.xboxTextures = counts[1];
    S().state.xboxSounds = counts[2];
}

// The job is over: what it ended with goes to the state.
void Finish(int code, const std::string& said, const char* fallback, bool readyOnSuccess) {
    std::lock_guard lock(S().mutex);
    State& state = S().state;
    state.last = state.job;
    state.job = State::Job::None;
    state.progress.clear();
    state.fraction = 0.0f;
    if (code == 0) {
        state.ready = readyOnSuccess;
    } else {
        state.error = code == -1 ? "The launcher program couldn't be started." : !said.empty() ? said : fallback;
    }
}

// The launcher program copies the game out of the image (launcher/Prepare.cs): "progress" lines, then exit code 0, or a
// line saying what went wrong and 1 (an error), 2 (the image is incomplete) or 3 (not the right disc).
void PrepareDisc(const std::string& image) {
    RT_LOGF(RT_TAG_RUNTIME, "setup: preparing %s\n", image.c_str());
    std::string said;
    const int code = RunJob({"--prepare", "--game=" + image}, said);
    RT_LOGF(RT_TAG_RUNTIME, "setup: the launcher program ended with %d%s%s\n", code, said.empty() ? "" : ": ", said.c_str());
    Finish(code, said, "Setting up the disc failed.", true);
}

// The PS2 or Xbox extras from the image (launcher/ExtrasJobs.cs), checked against the game's disc.
void AddExtras(const std::string& image) {
    RT_LOGF(RT_TAG_RUNTIME, "setup: extras from %s\n", image.c_str());
    std::string said, note;
    const int code = RunJob({"--extras", "add", UserData(), RuntimeConfigFile::PathToUtf8(RuntimeConfigFile::ResolvedDvdRoot()), image},
                            said, &note);
    RT_LOGF(RT_TAG_RUNTIME, "setup: the launcher program ended with %d%s%s\n", code, said.empty() ? "" : ": ", said.c_str());
    {
        std::lock_guard lock(S().mutex);
        S().state.note = code == 0 ? note : std::string();
    }
    CountExtras();
    Finish(code, said, "Copying the extras failed.", false);
}

void RemoveExtrasJob() {
    std::string said;
    const int code = RunJob({"--extras", "remove", UserData()}, said);
    RT_LOGF(RT_TAG_RUNTIME, "setup: extras removed (%d)\n", code);
    CountExtras();
    Finish(code, said, "The extras couldn't be removed.", false);
}

// Leaving the screen while a job runs (the window closed): the job stops too. Its half-copied folders are thrown away
// the next time.
struct StopJobOnExit {
    ~StopJobOnExit() {
        std::lock_guard lock(S().mutex);
        if (S().job != nullptr) SDL_KillProcess(S().job, true);
    }
};

// Starts what the player asked for since the last frame, on a thread of its own.
void StartAsked() {
    std::optional<std::pair<Pick, std::string>> picked;
    bool remove = false;
    {
        std::lock_guard lock(S().mutex);
        picked.swap(S().picked);
        remove = std::exchange(S().removeExtras, false);
        if (S().state.working()) return;
    }
    if (picked && picked->first == Pick::Folder) {
        const std::string why = GameFolder::Use(RuntimeConfigFile::PathFromUtf8(picked->second));
        std::lock_guard lock(S().mutex);
        S().state.error = why;
        S().state.note.clear();
        S().state.last = State::Job::Disc;
        S().state.ready = why.empty();
        return;
    }
    if (!picked && !remove) return;
    std::lock_guard lock(S().mutex);
    State& state = S().state;
    state.error.clear();
    state.note.clear();
    state.progress = "Starting";
    state.fraction = 0.0f;
    if (remove) {
        state.job = State::Job::RemoveExtras;
        state.progress = "Removing";
        std::thread(RemoveExtrasJob).detach();
    } else if (picked->first == Pick::Image) {
        state.job = State::Job::Disc;
        std::thread(PrepareDisc, picked->second).detach();
    } else {
        state.job = State::Job::Extras;
        std::thread(AddExtras, picked->second).detach();
    }
}

} // namespace

State Get() {
    std::lock_guard lock(S().mutex);
    return S().state;
}

void ChooseImage() { ShowDialog(Pick::Image); }
void ChooseFolder() { ShowDialog(Pick::Folder); }
void ChooseExtrasImage() { ShowDialog(Pick::Extras); }

void RemoveExtras() {
    std::lock_guard lock(S().mutex);
    S().removeExtras = true;
}

void BackToGame() {
    std::lock_guard lock(S().mutex);
    if (!S().state.working() && !S().state.choosing) S().back = true;
}

bool OpenDiscPageNextStart() {
    std::ofstream marker(DiscPageMarker(), std::ios::binary);
    marker << "F10 > Extras > Discs: the next start shows the disc page.\n";
    return static_cast<bool>(marker);
}

bool TakeDiscPageRequest() {
    std::error_code ec;
    return std::filesystem::remove(DiscPageMarker(), ec);
}

bool Run(const std::string& problem, bool discPage) {
    {
        std::lock_guard lock(S().mutex);
        S().state.problem = problem;
        S().state.discPage = discPage;
        S().state.helperFound = !LauncherHelper::Path().empty();
    }
    RT_LOGF(RT_TAG_RUNTIME, "setup: %s\n", discPage ? "showing the disc page" : "no usable disc, showing the setup screen");
    if (discPage && !LauncherHelper::Path().empty()) std::thread(CountExtras).detach();
    settings_overlay::ShowSetupScreen();
    StopJobOnExit stop;
    using Clock = std::chrono::steady_clock;
    Clock::time_point readyAt{};
    Clock::time_point next = Clock::now();
    for (;;) {
        StartAsked();

        UpdateAuroraAndProcessEvents();
        if (!g_auroraFrameActive.load(std::memory_order_acquire) && BeginAuroraFrame()) {
            g_auroraFrameActive.store(true, std::memory_order_release);
        }
        if (g_auroraFrameActive.load(std::memory_order_acquire)) {
            settings_overlay::Draw();
            VI_HLE_PresentFrame(/*presentedXfb=*/false, /*paceToRetrace=*/false);
        }

        {
            std::lock_guard lock(S().mutex);
            if (S().back) {
                RT_LOGF(RT_TAG_RUNTIME, "setup: back to the game\n");
                return true;
            }
        }
        // A new disc: a moment to read it, then the game starts again with it.
        if (Get().ready && GameRestart::Supported()) {
            if (readyAt == Clock::time_point{}) readyAt = Clock::now();
            if (Clock::now() - readyAt > std::chrono::milliseconds(1200)) {
                RT_LOGF(RT_TAG_RUNTIME, "setup: the disc is ready, starting again\n");
                return true;
            }
        }
        // About 60 frames a second: nothing here needs more.
        next += std::chrono::microseconds(16667);
        const Clock::time_point now = Clock::now();
        if (next > now) SDL_DelayPrecise(static_cast<Uint64>(std::chrono::duration_cast<std::chrono::nanoseconds>(next - now).count()));
        else next = now;
    }
}

} // namespace GameSetup
