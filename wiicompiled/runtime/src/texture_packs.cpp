#include "texture_packs.h"

#include "runtime_config.h"
#include "runtime_log.h"

#include <aurora/aurora.h>
#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_process.h>
#include <SDL3/SDL_properties.h>
#include <SDL3/SDL_timer.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <functional>
#include <mutex>
#include <thread>

namespace TexturePacks {
namespace {

struct Job {
    enum class Kind { List, Order, Remove, Download } kind = Kind::List;
    std::vector<std::string> args;  // after "--packs <job> <UserData>"
};

struct Shared {
    std::mutex mutex;
    std::condition_variable wake;
    std::deque<Job> queue;
    bool worker = false;
    State state;
    SDL_Process* download = nullptr;  // the running download: closing its input cancels it
    bool cancel = false;
};

// Never freed: the worker thread may still be finishing a job while the game exits.
Shared& S() {
    static Shared* shared = new Shared;
    return *shared;
}

std::atomic<bool> g_live{false};

std::filesystem::path FindHelper() {
#if defined(_WIN32)
    constexpr const char* kName = "FrightWorks-No100F-Launcher.exe";
#else
    constexpr const char* kName = "FrightWorks-No100F-Launcher";
#endif
    const auto exeDir = RuntimeConfigFile::ExecutableDirectory();
    if (!exeDir) return {};
    // A release (zip, installer, RecompLauncher, Linux package): the launcher on top, the game in data/. A source
    // checkout: the game in Play/, the launcher built into launcher/publish/.
    for (const std::filesystem::path& candidate : {exeDir->parent_path() / kName, *exeDir / kName,
                                                   exeDir->parent_path() / "launcher" / "publish" / kName}) {
        std::error_code ec;
        if (std::filesystem::is_regular_file(candidate, ec)) return candidate;
    }
    return {};
}

std::vector<std::string> Split(const std::string& line, char separator) {
    std::vector<std::string> fields;
    size_t start = 0;
    for (;;) {
        const size_t end = line.find(separator, start);
        fields.push_back(line.substr(start, end == std::string::npos ? std::string::npos : end - start));
        if (end == std::string::npos) return fields;
        start = end + 1;
    }
}

// Runs the launcher program; every line it prints goes to `line`. Its exit code, or -1 when it didn't start.
int Run(const std::string& job, const std::vector<std::string>& args, bool download,
        const std::function<void(const std::string&)>& line) {
    std::vector<std::string> words{RuntimeConfigFile::PathToUtf8(Helper()), "--packs", job,
                                   RuntimeConfigFile::PathToUtf8(RuntimeConfigFile::ApplicationDataDirectory())};
    words.insert(words.end(), args.begin(), args.end());
    if (download) words.push_back("--watch-stdin");
    std::vector<const char*> argv;
    for (const std::string& word : words) argv.push_back(word.c_str());
    argv.push_back(nullptr);

    const SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, argv.data());
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, download ? SDL_PROCESS_STDIO_APP : SDL_PROCESS_STDIO_NULL);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_NULL);
    SDL_Process* process = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    if (process == nullptr) {
        RT_LOG(RT_TAG_RUNTIME) << "texture packs: couldn't start " << words[0] << ": " << SDL_GetError() << std::endl;
        return -1;
    }
    if (download) {
        std::lock_guard lock(S().mutex);
        S().download = process;
        if (S().cancel) SDL_CloseIO(SDL_GetProcessInput(process));
    }
    // The pipe doesn't block: wait a moment when nothing has come yet.
    SDL_IOStream* output = SDL_GetProcessOutput(process);
    std::string pending;
    char buffer[4096];
    for (;;) {
        const size_t read = SDL_ReadIO(output, buffer, sizeof(buffer));
        if (read > 0) {
            pending.append(buffer, read);
            for (size_t end; (end = pending.find('\n')) != std::string::npos; pending.erase(0, end + 1)) {
                std::string text = pending.substr(0, end);
                if (!text.empty() && text.back() == '\r') text.pop_back();
                line(text);
            }
            continue;
        }
        if (SDL_GetIOStatus(output) != SDL_IO_STATUS_NOT_READY) break;  // the end, or the pipe broke
        SDL_Delay(20);
    }
    if (!pending.empty()) line(pending);
    int code = -1;
    SDL_WaitProcess(process, true, &code);
    if (download) {
        std::lock_guard lock(S().mutex);
        S().download = nullptr;
    }
    SDL_DestroyProcess(process);
    return code;
}

void Reload() {
    if (g_live.load()) aurora_texture_replacement_reload();
}

// One job; the state is updated under the lock as its output comes.
void Do(const Job& job) {
    Shared& s = S();
    std::string error;
    const auto keepError = [&](const std::string& text) {
        if (text.rfind("error ", 0) == 0) error = text.substr(6);
    };
    switch (job.kind) {
    case Job::Kind::List: {
        std::vector<Pack> packs;
        std::vector<Download> downloads;
        const int code = Run("list", {}, false, [&](const std::string& text) {
            keepError(text);
            const auto f = Split(text, '\t');
            if (f.size() == 6 && f[0] == "pack") {
                packs.push_back({f[1], f[4], f[5], f[2] == "on", f[3] == "known", f[3] == "xbox"});
            } else if (f.size() == 5 && f[0] == "download") {
                downloads.push_back({f[1], f[2], f[4], std::atoi(f[3].c_str())});
            }
        });
        std::lock_guard lock(s.mutex);
        if (code == 0) {
            s.state.packs = std::move(packs);
            s.state.downloads = std::move(downloads);
            s.state.listed = true;
        } else if (s.state.error.empty()) {
            s.state.error = !error.empty() ? error : "The launcher program couldn't look at the texture packs folder.";
        }
        return;
    }
    case Job::Kind::Order:
    case Job::Kind::Remove: {
        const bool order = job.kind == Job::Kind::Order;
        const int code = Run(order ? "order" : "remove", job.args, false, keepError);
        if (code == 0) Reload();
        std::lock_guard lock(s.mutex);
        if (code != 0) {
            s.state.error = !error.empty() ? error
                            : order        ? "The packs couldn't be put in that order."
                                           : "The pack couldn't be removed.";
        }
        return;
    }
    case Job::Kind::Download: {
        const int code = Run("download", job.args, true, [&](const std::string& text) {
            keepError(text);
            if (text.rfind("progress ", 0) != 0) return;
            const size_t space = text.find(' ', 9);
            std::lock_guard lock(s.mutex);
            s.state.fraction = std::clamp(static_cast<float>(std::atof(text.substr(9, space - 9).c_str())), 0.0f, 1.0f);
            s.state.progress = space == std::string::npos ? std::string() : text.substr(space + 1);
        });
        if (code == 0) Reload();
        std::lock_guard lock(s.mutex);
        if (code == 0) s.state.downloaded = true;
        else if (code != 4) s.state.error = !error.empty() ? error : "The download stopped.";  // 4: cancelled
        s.state.downloading.clear();
        s.state.progress.clear();
        s.state.fraction = 0.0f;
        s.cancel = false;
        return;
    }
    }
}

void Worker() {
    Shared& s = S();
    std::unique_lock lock(s.mutex);
    for (;;) {
        s.wake.wait(lock, [&] { return !s.queue.empty(); });
        const Job job = std::move(s.queue.front());
        s.queue.pop_front();
        s.state.working = true;
        lock.unlock();
        Do(job);
        // Every change is followed by a fresh list, so the menu shows the folder as it now is.
        if (job.kind != Job::Kind::List) Do(Job{});
        lock.lock();
        s.state.working = !s.queue.empty();
    }
}

void Queue(Job job) {
    Shared& s = S();
    if (Helper().empty()) return;
    std::lock_guard lock(s.mutex);
    if (job.kind == Job::Kind::List &&
        std::any_of(s.queue.begin(), s.queue.end(), [](const Job& queued) { return queued.kind == Job::Kind::List; })) {
        return;
    }
    if (job.kind != Job::Kind::List) s.state.error.clear();
    s.queue.push_back(std::move(job));
    s.state.working = true;
    if (!s.worker) {
        s.worker = true;
        std::thread(Worker).detach();
    }
    s.wake.notify_one();
}

} // namespace

void SetLive(bool live) noexcept { g_live.store(live); }
bool Live() noexcept { return g_live.load(); }

std::filesystem::path Folder() { return RuntimeConfigFile::ApplicationDataDirectory() / "texture_packs"; }

const std::filesystem::path& Helper() {
    static const std::filesystem::path helper = FindHelper();
    return helper;
}

State Get() {
    std::lock_guard lock(S().mutex);
    State state = S().state;
    state.helperFound = !Helper().empty();
    return state;
}

void Refresh() { Queue(Job{}); }

bool SetEnabled(const std::string& folder, bool on) {
    const std::filesystem::path dir = Folder() / RuntimeConfigFile::PathFromUtf8(folder);
    const std::filesystem::path flag = dir / "disabled";
    std::error_code ec;
    bool done = std::filesystem::is_directory(dir, ec);
    if (done && on) {
        std::filesystem::remove(flag, ec);
        done = !ec;
    } else if (done) {
        std::ofstream(flag, std::ios::binary).flush();
        done = std::filesystem::exists(flag, ec);
    }
    {
        std::lock_guard lock(S().mutex);
        for (Pack& pack : S().state.packs) {
            if (pack.folder == folder && done) pack.enabled = on;
        }
        S().state.error = done ? std::string() : "The pack couldn't be switched " + std::string(on ? "on." : "off.");
    }
    if (done) Reload();
    return done;
}

void SetOrder(std::vector<std::string> folders) {
    // The list shows the new order at once; the worker's list after the job shows the new folder names.
    {
        std::lock_guard lock(S().mutex);
        std::vector<Pack>& packs = S().state.packs;
        std::stable_sort(packs.begin(), packs.end(), [&](const Pack& a, const Pack& b) {
            return std::find(folders.begin(), folders.end(), a.folder) < std::find(folders.begin(), folders.end(), b.folder);
        });
    }
    Queue({Job::Kind::Order, std::move(folders)});
}

void Remove(const std::string& folder) { Queue({Job::Kind::Remove, {folder}}); }

void StartDownload(const std::string& id) {
    {
        std::lock_guard lock(S().mutex);
        if (!S().state.downloading.empty()) return;
        S().state.downloading = id;
        S().state.progress = "Starting";
        S().state.fraction = 0.0f;
        S().cancel = false;
    }
    Queue({Job::Kind::Download, {id}});
}

void CancelDownload() {
    std::lock_guard lock(S().mutex);
    if (S().state.downloading.empty()) return;
    S().cancel = true;
    S().state.progress = "Stopping";
    if (S().download != nullptr) {
        SDL_CloseIO(SDL_GetProcessInput(S().download));
    }
    // Still queued: taken out.
    for (auto it = S().queue.begin(); it != S().queue.end(); ++it) {
        if (it->kind == Job::Kind::Download) {
            S().queue.erase(it);
            S().state.downloading.clear();
            S().state.progress.clear();
            S().cancel = false;
            break;
        }
    }
}

void Shutdown() noexcept {
    std::lock_guard lock(S().mutex);
    S().queue.clear();
    if (S().download != nullptr && !S().cancel) {
        S().cancel = true;
        SDL_CloseIO(SDL_GetProcessInput(S().download));
    }
}

} // namespace TexturePacks
