#include "game_setup.h"

#include "aurora_events.h"
#include "file_browser.h"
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
enum class Pick { Image, Folder, Extras, ModZip };
constexpr Pick kPicks[] = {Pick::Image, Pick::Folder, Pick::Extras, Pick::ModZip};

struct Shared {
    std::mutex mutex;
    State state;
    std::optional<std::pair<Pick, std::string>> picked;  // from the dialog's thread, taken by Run
    bool removeExtras = false;                            // asked for, taken by Run
    std::optional<std::pair<std::string, bool>> switchMod;  // a mod to switch on or off, taken by Run
    bool refreshMods = false;                             // asked for, taken by Run
    std::optional<bool> replaceAnswer;                    // to "replace it?", taken by Run
    std::string replaceZip;                               // the zip whose mod is there already
    bool back = false;                                    // Back to the game
    SDL_Process* job = nullptr;                           // the launcher program at work
};

// Never freed: a job's thread may still be finishing while the game exits.
Shared& S() {
    static Shared* shared = new Shared;
    return *shared;
}

// F10's request for a page at the next start: an empty file in UserData, one name a page.
std::filesystem::path PageMarker(Page page) {
    return RuntimeConfigFile::ApplicationDataDirectory() / (page == Page::Mods ? "open-mods-page" : "open-disc-page");
}

// The dialog's answer, on whichever thread the system gives it.
void SDLCALL Picked(void* userdata, const char* const* files, int) {
    const Pick pick = *static_cast<const Pick*>(userdata);
    std::lock_guard lock(S().mutex);
    S().state.choosing = false;
    if (files == nullptr) {
        S().state.last = pick == Pick::Extras ? State::Job::Extras : pick == Pick::ModZip ? State::Job::Mods : State::Job::Disc;
        S().state.error = std::string("The ") + (pick == Pick::Folder ? "folder" : "file") + " dialog couldn't open: " +
                          SDL_GetError();
        return;
    }
    if (files[0] == nullptr) return;  // cancelled
    S().picked.emplace(pick, std::string(files[0]));
}

// A pick started from a controller: the overlay's own browser (file_browser.h), which a pad can drive.
void ShowBrowser(Pick pick) {
    using Mode = FileBrowser::Mode;
    const auto done = [pick](std::optional<std::string> chosen) {
        std::lock_guard lock(S().mutex);
        S().state.choosing = false;
        if (chosen) S().picked.emplace(pick, std::move(*chosen));
    };
    switch (pick) {
    case Pick::Image:
        FileBrowser::Open(Mode::File, "Choose your disc image", "disc image", {".iso", ".gcm", ".ciso"}, done);
        break;
    case Pick::Folder: FileBrowser::Open(Mode::Folder, "Choose the folder Dolphin extracted", "", {}, done); break;
    case Pick::Extras: FileBrowser::Open(Mode::File, "Choose a PS2 or Xbox disc image", "disc image", {".iso"}, done); break;
    case Pick::ModZip: FileBrowser::Open(Mode::File, "Choose a mod's zip", "mod zip", {".zip"}, done); break;
    }
}

// The system's file dialog for the mouse and keyboard, the overlay's browser for a controller. SDL's dialogs belong to
// the thread that owns the window (aurora's window owner on Windows).
void ShowDialog(Pick pick, bool pad) {
    {
        std::lock_guard lock(S().mutex);
        if (S().state.choosing || S().state.working() || S().state.ready) return;
        S().state.choosing = true;
    }
    if (pad) {
        ShowBrowser(pick);
        return;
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
        static const SDL_DialogFileFilter kMods[] = {{"Mods (*.zip)", "zip"}, {"All files", "*"}};
        void* tag = const_cast<Pick*>(&kPicks[static_cast<int>(pick)]);
        switch (pick) {
        case Pick::Folder: SDL_ShowOpenFolderDialog(&Picked, tag, window, nullptr, false); break;
        case Pick::Image: SDL_ShowOpenFileDialog(&Picked, tag, window, kGameCube, 2, nullptr, false); break;
        case Pick::Extras: SDL_ShowOpenFileDialog(&Picked, tag, window, kExtras, 2, nullptr, false); break;
        case Pick::ModZip: SDL_ShowOpenFileDialog(&Picked, tag, window, kMods, 2, nullptr, false); break;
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

std::string DvdRoot() { return RuntimeConfigFile::PathToUtf8(RuntimeConfigFile::ResolvedDvdRoot()); }

// The launcher program's mods jobs (launcher/ModJobs.cs): lists the mods, building their level patches first; `zip`:
// adds that mod before (replacing one of its name with `replace`). The list it prints replaces the page's.
void ModsJob(std::string zip, bool replace) {
    std::vector<std::string> args{"--mods", zip.empty() ? "list" : "add", UserData(), DvdRoot()};
    if (!zip.empty()) args.push_back(zip);
    if (replace) args.push_back("--replace");
    std::vector<Mod> mods;
    std::string note, exists, said;
    const auto process = [](SDL_Process* running) {
        std::lock_guard lock(S().mutex);
        S().job = running;
    };
    const int code = LauncherHelper::Run(args, false, process, [&](const std::string& text) {
        if (text.rfind("mod on ", 0) == 0 || text.rfind("mod off ", 0) == 0) {
            const bool on = text[5] == 'n';
            mods.push_back({text.substr(on ? 7 : 8), on, {}});
        } else if (text.rfind("status ", 0) == 0) {
            if (!mods.empty()) mods.back().status = text.substr(7);
        } else if (text.rfind("note ", 0) == 0) {
            note = text.substr(5);
        } else if (text.rfind("exists ", 0) == 0) {
            exists = text.substr(7);
        } else if (text.rfind("error ", 0) == 0) {
            said = text.substr(6);
        }
    });
    RT_LOGF(RT_TAG_RUNTIME, "setup: mods %s ended with %d (%zu mods)%s%s\n", args[1].c_str(), code, mods.size(),
            said.empty() ? "" : ": ", said.c_str());
    std::lock_guard lock(S().mutex);
    State& state = S().state;
    state.last = State::Job::Mods;
    state.job = State::Job::None;
    state.progress.clear();
    if (code == 0) {
        state.mods = std::move(mods);
        state.modsNote = note;
        state.modsListed = true;
    } else if (code == 3 && !exists.empty()) {
        state.replaceMod = exists;
        S().replaceZip = zip;
    } else {
        state.error = code == -1 ? "The launcher program couldn't be started." : !said.empty() ? said : "The mods couldn't be read.";
    }
}

// Writes or removes the "disabled" file the game and the launcher read (hle/storage/riivolution.cpp). An error, or "".
std::string SetModOn(const std::string& name, bool on) {
    const auto flag = RuntimeConfigFile::ApplicationDataDirectory() / "mods" / RuntimeConfigFile::PathFromUtf8(name) / "disabled";
    std::error_code ec;
    if (on) {
        std::filesystem::remove(flag, ec);
    } else if (!std::filesystem::exists(flag, ec)) {
        std::ofstream(flag, std::ios::binary).close();
        if (!std::filesystem::exists(flag, ec)) return "Couldn't switch " + name + " off.";
    }
    return ec ? "Couldn't switch " + name + " on: " + ec.message() : std::string();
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
    std::optional<std::pair<std::string, bool>> switchMod;
    std::optional<bool> replaceAnswer;
    bool remove = false, refresh = false;
    std::string replaceZip;
    {
        std::lock_guard lock(S().mutex);
        if (S().state.working()) return;
        picked.swap(S().picked);
        switchMod.swap(S().switchMod);
        replaceAnswer.swap(S().replaceAnswer);
        remove = std::exchange(S().removeExtras, false);
        refresh = std::exchange(S().refreshMods, false);
        if (replaceAnswer) {
            replaceZip = std::exchange(S().replaceZip, {});
            S().state.replaceMod.clear();
        }
    }
    // The mods page: each change lists the mods again, which builds their level patches.
    std::string modZip;
    bool replace = false;
    if (picked && picked->first == Pick::ModZip) {
        modZip = picked->second;
        picked.reset();
    } else if (replaceAnswer) {
        if (!*replaceAnswer) return;
        modZip = replaceZip;
        replace = true;
    }
    if (!modZip.empty() || switchMod || refresh) {
        std::string why;
        if (switchMod) why = SetModOn(switchMod->first, switchMod->second);
        std::lock_guard lock(S().mutex);
        State& state = S().state;
        state.error = why;
        state.last = State::Job::Mods;
        state.job = State::Job::Mods;
        state.progress = modZip.empty() ? "Looking at the mods" : "Adding the mod";
        std::thread(ModsJob, modZip, replace).detach();
        return;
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

void ChooseImage(bool pad) { ShowDialog(Pick::Image, pad); }
void ChooseFolder(bool pad) { ShowDialog(Pick::Folder, pad); }
void ChooseExtrasImage(bool pad) { ShowDialog(Pick::Extras, pad); }

void RemoveExtras() {
    std::lock_guard lock(S().mutex);
    S().removeExtras = true;
}

void SwitchMod(const std::string& name, bool on) {
    std::lock_guard lock(S().mutex);
    S().switchMod.emplace(name, on);
}

void ChooseModZip(bool pad) { ShowDialog(Pick::ModZip, pad); }

void ReplaceMod(bool replace) {
    std::lock_guard lock(S().mutex);
    S().replaceAnswer = replace;
}

void RefreshMods() {
    std::lock_guard lock(S().mutex);
    S().refreshMods = true;
}

void BackToGame() {
    std::lock_guard lock(S().mutex);
    if (!S().state.working() && !S().state.choosing) S().back = true;
}

bool OpenPageNextStart(Page page) {
    std::ofstream marker(PageMarker(page), std::ios::binary);
    marker << "F10 > Extras: the next start shows this page.\n";
    return static_cast<bool>(marker);
}

Page TakePageRequest() {
    std::error_code ec;
    // Both asked for (a restart that never happened): the later click wins, the other is dropped.
    const bool mods = std::filesystem::remove(PageMarker(Page::Mods), ec);
    const bool discs = std::filesystem::remove(PageMarker(Page::Discs), ec);
    return mods ? Page::Mods : discs ? Page::Discs : Page::Setup;
}

bool Run(const std::string& problem, Page page) {
    const bool helper = !LauncherHelper::Path().empty();
    {
        std::lock_guard lock(S().mutex);
        S().state.problem = problem;
        S().state.page = page;
        S().state.fromGame = page != Page::Setup;
        S().state.helperFound = helper;
    }
    RT_LOGF(RT_TAG_RUNTIME, "setup: %s\n", page == Page::Mods    ? "showing the mods page"
                                          : page == Page::Discs ? "showing the disc page"
                                                                : "no usable disc, showing the setup screen");
    if (page == Page::Discs && helper) std::thread(CountExtras).detach();
    if (page == Page::Mods && helper) RefreshMods();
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
