#pragma once

#include <filesystem>
#include <string>

// The player's own copy of the game, extracted with Dolphin ("Extract Entire Disc"):
// a folder holding files/ and sys/. This port runs only the disc its addresses come from;
// other discs place the game's code elsewhere.
namespace GameFolder {

// The extracted game at `path` (or its DATA subfolder); empty when there is none.
std::filesystem::path Find(const std::filesystem::path& path);

// Why the game at `root` can't be used ("" when it can): not an extracted disc, or another game or
// revision, read from sys/boot.bin.
std::string Problem(const std::filesystem::path& root);

// At startup, before anything reads the disc: true when there is a usable extracted game, the folder Config.toml names
// or (Windows) a "game" folder next to the program, which needs no questions. Otherwise `problem` says what is wrong
// with the folder Config.toml names, "" when none is set up yet: the game then shows its setup screen (game_setup.h),
// or quits with kNoGameExitCode where it has none.
bool Check(std::string& problem);

// A folder the player picked on the setup screen (the extracted game, or the folder above its DATA): "" when it is a
// usable extracted game, which is then saved to Config.toml; else why it can't be used.
std::string Use(const std::filesystem::path& picked);

// The exit code when there is no usable game folder and the game can't ask for one (under RecompLauncher, whose own
// setup step chose it): recomplauncher.json's exit_codes shows the player a message for it instead of a crash report.
constexpr int kNoGameExitCode = 3;

} // namespace GameFolder
