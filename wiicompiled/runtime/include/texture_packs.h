#pragma once

#include <filesystem>
#include <string>
#include <vector>

// The texture packs in the game's own menu (F10 > Extras > Texture packs), with what the launcher's Extras > Textures
// does. The launcher program does the file work with no window (launcher/PackJobs.cs: list, order, remove, download),
// one job at a time on a worker thread; switching a pack on or off is the "disabled" file in its folder, written here.
// After a change the renderer reads the folders again (aurora_texture_replacement_reload) and the game shows it straight
// away, unless texture replacement was off when the game started (Live): then it shows at the next start.
namespace TexturePacks {

struct Pack {
    std::string folder;  // its folder in texture_packs (the number in front is its place)
    std::string name;
    std::string about;  // a downloaded pack's description and credit; empty for the others
    bool enabled = true;
    bool known = false;  // downloaded from the launcher's list: the menu can remove it
    bool xbox = false;   // the player's Xbox textures (the launcher copies them from an Xbox disc)
};

struct Download {
    std::string id;  // the pack's folder name without its number
    std::string name;
    std::string about;
    int megabytes = 0;
};

struct State {
    bool helperFound = false;
    bool listed = false;   // a list has come back since the game started
    bool working = false;  // a job is running
    std::vector<Pack> packs;  // in the game's order (the first wins)
    std::vector<Download> downloads;  // the launcher's packs not downloaded yet
    std::string downloading;  // the id of the pack being downloaded
    std::string progress;     // its progress, as text
    float fraction = 0.0f;
    std::string error;  // the last failed job's message, until the next job
    bool downloaded = false;  // a download finished since the game started
};

// main(): whether the renderer indexes texture replacements in this run (aurora's allowTextureReplacements).
void SetLive(bool live) noexcept;
bool Live() noexcept;

// <UserData>/texture_packs.
std::filesystem::path Folder();
// The launcher program that does the jobs, or empty when it isn't beside the game.
const std::filesystem::path& Helper();

State Get();
// Looks at the folder again (a list job). Waits for a running job, then runs.
void Refresh();
// Writes or deletes the pack's "disabled" file. False when that failed (State::error says why).
bool SetEnabled(const std::string& folder, bool on);
// Every folder in the new order (current names): the launcher program renumbers them.
void SetOrder(std::vector<std::string> folders);
void Remove(const std::string& folder);
void StartDownload(const std::string& id);
void CancelDownload();
// Before the game quits or restarts: a download is told to stop (it cleans up after itself).
void Shutdown() noexcept;

} // namespace TexturePacks
