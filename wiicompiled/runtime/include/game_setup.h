#pragma once

#include <string>

// The setup screen: the F10 board with one page, shown before the game loads anything.
// - The game started with no usable disc (game_folder.h): the page asks for the player's disc, in place of the
//   launcher's first start.
// - F10 > Extras > Discs: the game restarts onto the page (the disc page), where the disc and the PS2 / Xbox extras
//   can change while nothing of them is in use, as the launcher's Extras > Discs does with the game closed.
// A disc image is set up by the launcher program with no window (launcher/Prepare.cs, `--prepare --game=<image>`); a
// folder Dolphin extracted is checked and saved here; the extras are the launcher's too (launcher/ExtrasJobs.cs,
// `--extras`). Then the game starts again.
namespace GameSetup {

struct State {
    bool discPage = false;     // opened from F10 (there is a disc): the extras and Back to the game too
    bool helperFound = false;  // the launcher program is beside the game: images can be set up
    bool choosing = false;     // the system's file or folder dialog is open
    enum class Job { None, Disc, Extras, RemoveExtras } job = Job::None;  // what the launcher program is doing
    Job last = Job::None;      // what `error` and `note` are about (a folder choice: Disc)
    float fraction = 0.0f;     // of the work, while a job runs
    std::string progress;      // what it is doing, while a job runs
    std::string problem;       // what was wrong with the game folder at start ("" when none was set up)
    std::string error;         // why the last choice didn't work
    std::string note;          // what the last extras job wants said (some cutscenes weren't on the disc)
    bool ready = false;        // a new disc is set up: the game starts again
    // The extras now: -1 until the launcher program has counted them.
    int cutscenes = -1, xboxTextures = -1, xboxSounds = -1;
    bool working() const { return job != Job::None; }
};

State Get();

// The system's file dialog for a disc image (.iso, .gcm, .ciso), then the launcher program sets it up.
void ChooseImage();
// The system's folder dialog for a folder Dolphin extracted the disc to.
void ChooseFolder();
// The system's file dialog for a PS2 or Xbox disc image, then the launcher program copies the extras from it.
void ChooseExtrasImage();
// Removes the PS2 and Xbox extras.
void RemoveExtras();
// Leaves the disc page: the game starts again.
void BackToGame();

// F10 > Extras > Discs: the next start shows the disc page. The caller then restarts the game (GameRestart).
bool OpenDiscPageNextStart();
// At start: true when the disc page was asked for (once).
bool TakeDiscPageRequest();

// Shows the setup screen until the disc is set up or the player goes back to the game, after aurora_initialize and
// before the game's code is loaded. `problem`: GameFolder::Check's; `discPage`: TakeDiscPageRequest's. True when the
// game should start again (GameRestart). Where the game can't restart itself the screen stays, saying to start it
// again. Quitting (F10's Quit, closing the window) leaves as it does in game.
bool Run(const std::string& problem, bool discPage);

} // namespace GameSetup
