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

struct CpuContext;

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
    std::array<uint32_t, 26> warps{};
    const bool warpsValid = no100f_devmenu::ReadWarps(read, warps);
    if (warpsValid) {
        bool all = true;
        for (const uint32_t flag : warps) all = all && flag == 1;
        if (all) grant("all-warps");
    }
    return powersValid && snacksValid && finishedValid && warpsValid;
}

void Update();
void SubscribeEvents(EventCallbacks callbacks);
// A whole save was loaded from / written to the memory card slot file `file` (no100f_speedrun.cpp, any thread).
void SaveRead(const std::string& file);
void SaveWritten(const std::string& file);
// Developer tools were on when the game started: nothing unlocks for the whole run.
bool DevToolsRun();
// This run can't unlock achievements: Developer tools, or a save marked by them was loaded.
bool Ineligible();
std::filesystem::path IneligibleSavesDirectory();
void BossDied(unsigned boss);
void PlayPendingNotification(CpuContext* ctx);
const Entry* NotificationEntry(bool overlayBlocked);
std::filesystem::path Directory();
} // namespace no100f_achievements
