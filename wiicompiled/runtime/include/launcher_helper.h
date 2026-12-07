#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

struct SDL_Process;

// The game's helper, FrightWorks-No100F (built from the FrightWorks launcher's helper/), run with no window for a file
// job the game itself doesn't do: texture packs (`--packs`, texture_packs.h), setting up the disc from an image
// (`--prepare`, game_setup.h), mods and extras. The jobs live in launcher/PackJobs.cs, launcher/Prepare.cs and the
// files beside them; each prints its progress as lines.
namespace LauncherHelper {

// The helper beside the game (or, from an older release, its launcher), empty when there is none.
const std::filesystem::path& Path();

// Runs it with `args` and waits for it: every line it prints goes to `line` (stdout only). With `input` its standard
// input is a pipe the job watches (closing it, SDL_CloseIO(SDL_GetProcessInput(process)), asks it to stop). `process`
// is told the running process once it starts and nullptr before it is destroyed, so another thread can stop it. The
// job's exit code, or -1 when it didn't start.
int Run(const std::vector<std::string>& args, bool input, const std::function<void(SDL_Process*)>& process,
        const std::function<void(const std::string&)>& line);

} // namespace LauncherHelper
