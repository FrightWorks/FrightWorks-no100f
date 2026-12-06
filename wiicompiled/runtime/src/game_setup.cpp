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
#include <cstdlib>
#include <mutex>
#include <optional>
#include <thread>

extern std::atomic_bool g_auroraFrameActive;  // hle/vi.cpp

namespace GameSetup {
namespace {

struct Shared {
    std::mutex mutex;
    State state;
    std::optional<std::string> pickedImage;   // from the dialog's thread, taken by Run
    std::optional<std::string> pickedFolder;
    SDL_Process* prepare = nullptr;           // the launcher program setting an image up
};

// Never freed: the job's thread may still be finishing while the game exits.
Shared& S() {
    static Shared* shared = new Shared;
    return *shared;
}

// The dialog's answer, on whichever thread the system gives it.
void SDLCALL Picked(void* userdata, const char* const* files, int) {
    const bool folder = userdata != nullptr;
    std::lock_guard lock(S().mutex);
    S().state.choosing = false;
    if (files == nullptr) {
        S().state.error = std::string("The ") + (folder ? "folder" : "file") + " dialog couldn't open: " + SDL_GetError();
        return;
    }
    if (files[0] == nullptr) return;  // cancelled
    (folder ? S().pickedFolder : S().pickedImage) = std::string(files[0]);
}

// SDL's dialogs belong to the thread that owns the window (aurora's window owner on Windows).
void ShowDialog(bool folder) {
    {
        std::lock_guard lock(S().mutex);
        if (S().state.choosing || S().state.working || S().state.ready) return;
        S().state.choosing = true;
    }
    const auto show = [folder] {
        SDL_Window* window = SDL_GetKeyboardFocus();
        if (window == nullptr) {
            int count = 0;
            if (SDL_Window** windows = SDL_GetWindows(&count)) {
                if (count > 0) window = windows[0];
                SDL_free(windows);
            }
        }
        static const SDL_DialogFileFilter kImages[] = {{"GameCube disc images (*.iso, *.gcm, *.ciso)", "iso;gcm;ciso"},
                                                       {"All files", "*"}};
        // The userdata only says which dialog answered.
        if (folder) SDL_ShowOpenFolderDialog(&Picked, &S(), window, nullptr, false);
        else SDL_ShowOpenFileDialog(&Picked, nullptr, window, kImages, 2, nullptr, false);
    };
    if (aurora::window_owner::enabled()) aurora::window_owner::submit(show);
    else show();
}

// The launcher program copies the game out of the image (launcher/Prepare.cs): "progress <0..1> <text>" lines, then
// exit code 0, or a line saying what went wrong and 1 (an error), 2 (the image is incomplete) or 3 (not the right disc).
void Prepare(const std::string& image) {
    RT_LOGF(RT_TAG_RUNTIME, "setup: preparing %s\n", image.c_str());
    std::string said;
    const auto process = [](SDL_Process* running) {
        std::lock_guard lock(S().mutex);
        S().prepare = running;
    };
    const int code = LauncherHelper::Run({"--prepare", "--game=" + image}, false, process, [&](const std::string& text) {
        if (text.rfind("progress ", 0) != 0) {
            if (!text.empty()) said = text;
            return;
        }
        const size_t space = text.find(' ', 9);
        std::lock_guard lock(S().mutex);
        S().state.fraction = std::clamp(static_cast<float>(std::atof(text.substr(9, space - 9).c_str())), 0.0f, 1.0f);
        S().state.progress = space == std::string::npos ? std::string() : text.substr(space + 1);
    });
    RT_LOGF(RT_TAG_RUNTIME, "setup: the launcher program ended with %d%s%s\n", code, said.empty() ? "" : ": ", said.c_str());
    std::lock_guard lock(S().mutex);
    State& state = S().state;
    state.working = false;
    state.progress.clear();
    state.fraction = 0.0f;
    if (code == 0) {
        state.ready = true;
    } else {
        state.error = code == -1     ? "The launcher program couldn't be started to set the disc up."
                      : !said.empty() ? said
                                      : "Setting up the disc failed.";
    }
}

// Leaving the screen while an image is being set up (the window closed): the job stops too. Its half-copied folder is
// thrown away the next time.
struct StopPrepareOnExit {
    ~StopPrepareOnExit() {
        std::lock_guard lock(S().mutex);
        if (S().prepare != nullptr) SDL_KillProcess(S().prepare, true);
    }
};

} // namespace

State Get() {
    std::lock_guard lock(S().mutex);
    return S().state;
}

void ChooseImage() { ShowDialog(false); }
void ChooseFolder() { ShowDialog(true); }

bool Run(const std::string& problem) {
    {
        std::lock_guard lock(S().mutex);
        S().state.problem = problem;
        S().state.helperFound = !LauncherHelper::Path().empty();
    }
    RT_LOGF(RT_TAG_RUNTIME, "setup: no usable disc, showing the setup screen\n");
    settings_overlay::ShowSetupScreen();
    StopPrepareOnExit stop;
    using Clock = std::chrono::steady_clock;
    Clock::time_point readyAt{};
    Clock::time_point next = Clock::now();
    for (;;) {
        std::optional<std::string> image, folder;
        {
            std::lock_guard lock(S().mutex);
            image.swap(S().pickedImage);
            folder.swap(S().pickedFolder);
            if (image) {
                S().state.error.clear();
                S().state.working = true;
                S().state.progress = "Starting";
                S().state.fraction = 0.0f;
            }
        }
        if (image) std::thread(Prepare, *image).detach();
        if (folder) {
            const std::string why = GameFolder::Use(RuntimeConfigFile::PathFromUtf8(*folder));
            std::lock_guard lock(S().mutex);
            S().state.error = why;
            S().state.ready = why.empty();
        }

        UpdateAuroraAndProcessEvents();
        if (!g_auroraFrameActive.load(std::memory_order_acquire) && BeginAuroraFrame()) {
            g_auroraFrameActive.store(true, std::memory_order_release);
        }
        if (g_auroraFrameActive.load(std::memory_order_acquire)) {
            settings_overlay::Draw();
            VI_HLE_PresentFrame(/*presentedXfb=*/false, /*paceToRetrace=*/false);
        }

        // Ready: a moment to read it, then the game starts again with the disc.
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
