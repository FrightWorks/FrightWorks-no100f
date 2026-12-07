#pragma once

#include "no100f_devmenu_progress.h"
#include "no100f_devmenu_state.h"
#include "no100f_achievement_events.h"
#include "no100f_progress.h"

#include <array>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <system_error>
#include <vector>

namespace no100f_achievements {

struct Entry {
    const char* id;
    const char* label;
    const char* group;
    const char* description;
};

inline constexpr Entry kEntries[] = {
#define ACHIEVEMENT(id, label, group, description) {id, label, group, description},
#include "no100f_achievement_catalog.inc"
#undef ACHIEVEMENT
};
inline constexpr size_t kCount = sizeof(kEntries) / sizeof(kEntries[0]);
inline constexpr uint32_t kMapReceived = 0x80270FD8;

// Achievement ids for the power-ups. Kept apart from the dev menu keys so a rename there can't change an
// achievement's id (marker folder names, icons and launcher events all use these).
inline constexpr std::pair<const char*, const char*> kPowerupAchievements[] = {
    {"Map", "powerup-map"},
    {"Shovel", "powerup-shovel"},
    {"Spring", "powerup-springs"},
    {"FootballHelmet", "powerup-helmet"},
    {"LampShade", "powerup-lamp"},
    {"Slippers", "powerup-slippers"},
    {"BlackKnight", "powerup-knight-armor"},
    {"StickyBoots", "powerup-galoshes"},
    {"LightningBolt", "powerup-super-smash"},
    {"LightningBoltStun", "powerup-super-sonic-smash"},
    {"Umbrella", "powerup-umbrella"},
    {"Plungers", "powerup-plunger-boots"},
    {"BubbleGum", "powerup-bubblegum"},
    {"SoapBar", "powerup-soap-bubbles"},
};

// The game's movie table (main.dol 0x801C5EB8, 136 bytes an entry, entry N plays cinN.bik, its name at +8): +0 is
// nonzero once the movie has played, kept in the save. The Monster Gallery's "Cinematic N Unlocked" variables read
// it (getters 0x800D50A8, 0x800D5038, 0x800D4FC8 through 0x80045EE8). The first three bosses' defeat movies play
// right after each win (o008 cin3, g009 cin5, w028 cin7), so a loaded save shows those bosses beaten through them;
// the live unlock still comes from the boss's death (BossDied).
inline constexpr uint32_t kMovieTable = 0x801C5EB8, kMovieEntrySize = 136;
struct BossMovie {
    const char* id;
    uint32_t movie;  // N in cinN.bik
};
inline constexpr BossMovie kBossMovies[] = {
    {"boss-black-knight", 3},
    {"boss-green-ghost", 5},
    {"boss-redbeard", 7},
};

inline const char* PowerupAchievement(const char* key) {
    for (const auto& [power, id] : kPowerupAchievements)
        if (std::string_view(power) == key) return id;
    return nullptr;
}

enum class Marker { Locked, Unlocked, Error };

// Each unlock is a directory: creating it publishes the complete marker atomically and never
// replaces another process's unlock. Unknown and malformed entries are not unlocks.
inline Marker ReadMarker(const std::filesystem::path& root, const char* id, std::error_code& ec) {
    ec.clear();
    const auto status = std::filesystem::symlink_status(root / id, ec);
    if (ec == std::errc::no_such_file_or_directory) { ec.clear(); return Marker::Locked; }
    if (ec) return Marker::Error;
    if (!std::filesystem::exists(status)) return Marker::Locked;
    if (!std::filesystem::is_directory(status)) {
        ec = std::make_error_code(std::errc::invalid_argument);
        return Marker::Error;
    }
    return Marker::Unlocked;
}

inline bool Unlock(const std::filesystem::path& root, const char* id, std::error_code& ec, bool* created = nullptr) {
    if (created) *created = false;
    const Marker before = ReadMarker(root, id, ec);
    if (before == Marker::Unlocked) return true;
    if (before == Marker::Error) return false;
    std::filesystem::create_directories(root, ec);
    if (ec) return false;
    const bool made = std::filesystem::create_directory(root / id, ec);
    if (ec && ec != std::errc::file_exists) return false;
    const bool unlocked = ReadMarker(root, id, ec) == Marker::Unlocked;
    if (created) *created = unlocked && made;
    return unlocked;
}

// Saves that can't unlock achievements: one empty folder per save slot file, named after it, in the saves folder
// (so they move with the saves). A run with Developer tools on marks every slot it writes; a run without them clears
// the mark of a slot it writes; loading a marked slot makes the rest of that run ineligible too.
inline bool SaveMarked(const std::filesystem::path& root, const std::string& file) {
    std::error_code ec;
    return std::filesystem::is_directory(std::filesystem::symlink_status(root / file, ec));
}

inline bool MarkSave(const std::filesystem::path& root, const std::string& file, bool ineligible, std::error_code& ec) {
    ec.clear();
    if (ineligible) {
        std::filesystem::create_directories(root / file, ec);
        return !ec && SaveMarked(root, file);
    }
    std::filesystem::remove(root / file, ec);
    return !ec && !SaveMarked(root, file);
}

// Takes out the unlock markers of `ids` (the launcher's "Reset local achievements", MainWindow.ResetAchievementMarkers):
// all or nothing. A missing folder or marker is fine; a marker that isn't an empty folder, or a folder that isn't a
// normal one, stops it before anything is removed.
template <typename Ids>
bool ResetMarkers(const std::filesystem::path& root, const Ids& ids, std::string& problem) {
    namespace fs = std::filesystem;
    problem.clear();
    std::error_code ec;
    const auto rootStatus = fs::symlink_status(root, ec);
    if (ec == std::errc::no_such_file_or_directory || (!ec && !fs::exists(rootStatus))) return true;
    if (ec || !fs::is_directory(rootStatus)) {
        problem = "The achievements folder is not a normal folder.";
        return false;
    }
    std::vector<fs::path> markers;
    for (const auto& id : ids) {
        const fs::path marker = root / id;
        const auto status = fs::symlink_status(marker, ec);
        if (ec == std::errc::no_such_file_or_directory || (!ec && !fs::exists(status))) continue;
        if (ec || !fs::is_directory(status)) {
            problem = std::string("The achievement marker for ") + id + " is not a normal folder.";
            return false;
        }
        if (fs::directory_iterator(marker, ec) != fs::directory_iterator() || ec) {
            problem = std::string("The achievement marker for ") + id + " is not empty.";
            return false;
        }
        markers.push_back(marker);
    }
    for (const auto& marker : markers) {
        fs::remove(marker, ec);
        if (ec) {
            problem = "Couldn't remove " + marker.filename().string() + ": " + ec.message();
            return false;
        }
    }
    return true;
}

template <typename Read, typename Grant>
bool Observe(Read read, Grant grant) {
    uint32_t flags = 0, map = 0;
    const bool powersValid = read(no100f_progress::kProgressFlags, flags) && read(kMapReceived, map) && map <= 1;
    if (powersValid) {
        for (const auto& power : no100f_devmenu::kPowerupList)
            if (!power.unused && no100f_devmenu::PowerupEnabled(power, power.bit ? flags : map))
                if (const char* id = PowerupAchievement(power.key)) grant(id);
    }
    uint32_t snacks = 0;
    const bool snacksValid = read(no100f_progress::kSnacksCollected, snacks);
    if (snacksValid && snacks == no100f_progress::kSnackTotal)
        grant("all-snacks");
    uint32_t finished = 0;
    const bool finishedValid = read(no100f_progress::kFinished, finished) && finished <= 1;
    if (finishedValid && finished == 1) grant("boss-mastermind");
    bool moviesValid = true;
    for (const BossMovie& boss : kBossMovies) {
        // The entry must still name its movie ("cinN" and the end of the string), or this isn't the table we know.
        const uint32_t entry = kMovieTable + boss.movie * kMovieEntrySize;
        uint32_t played = 0, name = 0, after = 0;
        if (!read(entry, played) || !read(entry + 8, name) || !read(entry + 12, after) ||
            name != (0x63696E30u | boss.movie) || after >> 24 != 0) {
            moviesValid = false;
            continue;
        }
        if (played != 0) grant(boss.id);
    }
    std::array<uint32_t, 26> warps{};
    const bool warpsValid = no100f_devmenu::ReadWarps(read, warps);
    if (warpsValid) {
        bool all = true;
        for (const uint32_t flag : warps) all = all && flag == 1;
        if (all) grant("all-warps");
    }
    return powersValid && snacksValid && finishedValid && moviesValid && warpsValid;
}

// The memory card slot of a save file ("ScoobyDoo" and two digits), or -1.
inline int SlotNumber(std::string_view file) {
    if (file.size() != 11 || file.substr(0, 9) != "ScoobyDoo" || file[9] < '0' || file[9] > '9' || file[10] < '0' ||
        file[10] > '9')
        return -1;
    return (file[9] - '0') * 10 + (file[10] - '0');
}

// The game's load menu lists slots 0-2 top to bottom, an empty slot keeping its row "Empty" (seen 2026-12-05).
inline constexpr int kLoadMenuSlots = 3;

struct LoadMenuNote {
    std::string title, body;  // both empty: nothing to show
};

// What the load menu should say about the saves marked by Developer tools (bit N = slot N).
inline LoadMenuNote DescribeMarkedSaves(uint32_t marked) {
    static constexpr const char* kRows[kLoadMenuSlots] = {"top", "middle", "bottom"};
    std::vector<const char*> rows;
    for (int slot = 0; slot < kLoadMenuSlots; ++slot)
        if (marked & (1u << slot)) rows.push_back(kRows[slot]);
    if (rows.empty()) return {};
    std::string which = rows[0];
    for (size_t i = 1; i < rows.size(); ++i) which += (i + 1 == rows.size() ? " and " : ", ") + std::string(rows[i]);
    const bool one = rows.size() == 1;
    return {"Made with Developer tools: " + which + (one ? " save" : " saves"),
            std::string(one ? "Playing it" : "Playing one") + " turns achievements off for the rest of the run."};
}

void Update();
// F10's "Reset local achievements": removes every unlock marker, and lets this run unlock them again (from the
// loaded save too). False with `problem` when nothing was removed.
bool ResetAll(std::string& problem);
void SubscribeEvents(EventCallbacks callbacks);
// The load menu read the header of save slot file `file` to list it (no100f_speedrun.cpp, any thread).
void SaveHeaderRead(const std::string& file);
// Overlay, each frame: the note for the game's load menu, while it lists a save marked by Developer tools.
LoadMenuNote LoadMenuNotice();
// Overlay, each frame: true while the "achievements are off" notice shows, after a marked save was loaded.
bool LoadedSaveNotice(bool overlayBlocked);
// A whole save was loaded from / written to the memory card slot file `file` (no100f_speedrun.cpp, any thread).
void SaveRead(const std::string& file);
void SaveWritten(const std::string& file);
// Developer tools were on when the game started: nothing unlocks for the whole run.
bool DevToolsRun();
// This run can't unlock achievements: Developer tools, or a save marked by them was loaded.
bool Ineligible();
std::filesystem::path IneligibleSavesDirectory();
void BossDied(unsigned boss);
// RecompLauncher started the game (no100f_recomplauncher.cpp, before gameplay): new unlocks hold their toast and sound
// for its "quiet" (HeldNotifications); `quiet` is asked on the overlay thread. The unlock markers are kept as always.
void ShowUnlocksThroughLauncher(bool (*quiet)());
const Entry* NotificationEntry(bool overlayBlocked);
std::filesystem::path Directory();
} // namespace no100f_achievements
