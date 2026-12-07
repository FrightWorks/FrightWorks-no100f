#include "launcher_helper.h"

#include "runtime_config.h"
#include "runtime_log.h"

#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_process.h>
#include <SDL3/SDL_properties.h>
#include <SDL3/SDL_timer.h>

namespace LauncherHelper {
namespace {

std::filesystem::path Find() {
#if defined(_WIN32)
    constexpr const char* kExe = ".exe";
#else
    constexpr const char* kExe = "";
#endif
    const std::string helper = std::string("FrightWorks-No100F") + kExe;
    // Releases before the FrightWorks launcher shipped this game's own launcher in its place: an old copy still works.
    const std::string old = std::string("FrightWorks-No100F-Launcher") + kExe;
    const auto exeDir = RuntimeConfigFile::ExecutableDirectory();
    if (!exeDir) return {};
    // A release (zip, installer, RecompLauncher, Linux package): the helper on top, the game in data/. A source
    // checkout: the game in Play/, the helper built into launcher/helper/publish/ (tools/build-helper.*).
    const std::filesystem::path top = exeDir->parent_path();
    const std::filesystem::path dev = top / "launcher" / "helper" / "publish" / helper;
    for (const std::filesystem::path& candidate : {top / helper, *exeDir / helper, dev, top / old, *exeDir / old}) {
        std::error_code ec;
        if (std::filesystem::is_regular_file(candidate, ec)) return candidate;
    }
    return {};
}

} // namespace

const std::filesystem::path& Path() {
    static const std::filesystem::path helper = Find();
    return helper;
}

int Run(const std::vector<std::string>& args, bool input, const std::function<void(SDL_Process*)>& process,
        const std::function<void(const std::string&)>& line) {
    std::vector<std::string> words{RuntimeConfigFile::PathToUtf8(Path())};
    words.insert(words.end(), args.begin(), args.end());
    std::vector<const char*> argv;
    for (const std::string& word : words) argv.push_back(word.c_str());
    argv.push_back(nullptr);

    const SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, argv.data());
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, input ? SDL_PROCESS_STDIO_APP : SDL_PROCESS_STDIO_NULL);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_NULL);
    SDL_Process* running = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    if (running == nullptr) {
        RT_LOG(RT_TAG_RUNTIME) << "helper: couldn't start " << words[0] << ": " << SDL_GetError() << std::endl;
        return -1;
    }
    if (process) process(running);
    // The pipe doesn't block: wait a moment when nothing has come yet.
    SDL_IOStream* output = SDL_GetProcessOutput(running);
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
    SDL_WaitProcess(running, true, &code);
    if (process) process(nullptr);
    SDL_DestroyProcess(running);
    return code;
}

} // namespace LauncherHelper
