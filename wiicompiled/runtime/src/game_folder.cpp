#include "game_folder.h"

#include "runtime_config.h"
#include "runtime_log.h"

#include <fstream>

namespace GameFolder {
namespace {

namespace fs = std::filesystem;

bool IsExtractedDisc(const fs::path& path) {
    std::error_code ec;
    return fs::is_directory(path / "files", ec) && fs::is_regular_file(path / "sys" / "fst.bin", ec);
}

} // namespace

fs::path Find(const fs::path& path) {
    if (path.empty()) {
        return {};
    }
    if (IsExtractedDisc(path)) {
        return path;
    }
    if (IsExtractedDisc(path / "DATA")) {
        return path / "DATA";
    }
    return {};
}

std::string Problem(const fs::path& root) {
    if (!IsExtractedDisc(root)) {
        return "That folder isn't an extracted game: it needs the files and sys folders Dolphin's Extract "
               "Entire Disc makes.";
    }
    std::ifstream boot(root / "sys" / "boot.bin", std::ios::binary);
    char header[8] = {};
    if (!boot.read(header, sizeof(header))) {
        return "That folder has no sys/boot.bin, so the game can't be identified.";
    }
    const std::string id(header, 6);
    const int revision = static_cast<unsigned char>(header[7]);
    if (id != "GIHE78") {
        return "That is " + id + ", not Scooby-Doo! Night of 100 Frights for the USA (GIHE78). This port runs "
               "only the USA disc, revision 1.";
    }
    if (revision != 1) {
        return "That is Scooby-Doo! Night of 100 Frights revision " + std::to_string(revision) +
               ". This port runs only revision 1 (Dolphin shows it under Properties > Info).";
    }
    return {};
}

bool Check(std::string& problem) {
    problem.clear();
#if defined(__ANDROID__)
    return true;  // the app chose and checked the folder
#else
#if defined(_WIN32)
    // A "game" folder next to the program needs no questions, and wins over the saved folder: installs
    // without the portable marker share one user data folder, so this is how two installs play two games
    // (say the original and a mod), each with its own saves (nand_path.h keeps saves per game).
    if (const auto exeDir = RuntimeConfigFile::ExecutableDirectory()) {
        if (const fs::path beside = Find(*exeDir / "game"); !beside.empty() && Problem(beside).empty()) {
            if (RuntimeConfigFile::DvdRoot().empty()) {
                RuntimeConfigFile::SetDvdRoot(beside);
            } else {
                RuntimeConfigFile::UseDvdRootForThisRun(beside);
            }
            RT_LOGF(RT_TAG_RUNTIME, "game folder: %s\n", RuntimeConfigFile::PathToUtf8(beside).c_str());
            return true;
        }
    }
#endif
    const fs::path named = RuntimeConfigFile::ResolvedDvdRoot();
    const fs::path configured = Find(named);
    if (!configured.empty() && (problem = Problem(configured)).empty()) {
        return true;
    }
    if (!named.empty() && configured.empty()) {
        problem = "The game folder FrightWorks was set up with isn't there any more (" + RuntimeConfigFile::PathToUtf8(named) +
                  "). Choose your disc again.";
    }
    RT_LOGF(RT_TAG_RUNTIME, "game folder: %s (dvd_root %s)\n", problem.empty() ? "none set up" : problem.c_str(),
            RuntimeConfigFile::PathToUtf8(named).c_str());
    return false;
#endif
}

std::string Use(const fs::path& picked) {
    const fs::path root = Find(picked);
    std::string problem = Problem(root.empty() ? picked : root);
    if (!problem.empty()) return problem;
    if (!RuntimeConfigFile::SetDvdRoot(root)) return "The folder couldn't be saved to Config.toml.";
    RT_LOGF(RT_TAG_RUNTIME, "game folder: %s\n", RuntimeConfigFile::PathToUtf8(root).c_str());
    return {};
}

} // namespace GameFolder
