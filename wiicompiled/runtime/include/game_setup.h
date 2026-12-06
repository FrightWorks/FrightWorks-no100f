#pragma once

#include <string>

// The setup screen: the game started with no usable disc (game_folder.h), so before anything else it shows the F10
// board with one page that asks for the player's disc, in place of the launcher's Discs page. A disc image is set up by
// the launcher program with no window (launcher/Prepare.cs, `--prepare --game=<image>`: copied out of the image, then
// [paths] dvd_root); a folder Dolphin extracted is checked and saved here. Then the game starts again with the disc.
namespace GameSetup {

struct State {
    bool helperFound = false;  // the launcher program is beside the game: disc images can be set up
    bool choosing = false;     // the system's file or folder dialog is open
    bool working = false;      // a disc image is being set up
    float fraction = 0.0f;     // of the work, while working
    std::string progress;      // what it is doing, while working
    std::string problem;       // what was wrong with the game folder at start ("" when none was set up)
    std::string error;         // why the last choice didn't work
    bool ready = false;        // the disc is set up: the game starts again
};

State Get();

// The system's file dialog for a disc image (.iso, .gcm, .ciso), then the launcher program sets it up.
void ChooseImage();
// The system's folder dialog for a folder Dolphin extracted the disc to.
void ChooseFolder();

// Shows the setup screen until the disc is set up, after aurora_initialize and before the game's code is loaded.
// `problem`: GameFolder::Check's. True when the disc is ready: the caller shuts down and starts the game again
// (GameRestart). Where the game can't restart itself the screen stays, saying to start it again. Quitting (F10's Quit,
// closing the window) leaves as it does in game.
bool Run(const std::string& problem);

} // namespace GameSetup
