#pragma once

#include <string>
#include <vector>

// The setup screen: the F10 board with one page, shown before the game loads anything.
// - The game started with no usable disc (game_folder.h): the page asks for the player's disc, in place of the
//   launcher's first start.
// - F10 > Extras > Discs: the game restarts onto the page (the disc page), where the disc and the PS2 / Xbox extras
//   can change while nothing of them is in use, as the launcher's Extras > Discs does with the game closed.
// - F10 > Extras > Mods: the same for the mods (the mods page), as the launcher's Mods page.
// A disc image is set up by the launcher program with no window (launcher/Prepare.cs, `--prepare --game=<image>`); a
// folder Dolphin extracted is checked and saved here; the extras and the mods are the launcher's too
// (launcher/ExtrasJobs.cs, `--extras`; launcher/ModJobs.cs, `--mods`). Then the game starts again.
namespace GameSetup {

enum class Page { Setup, Discs, Mods };

struct Mod {
    std::string name;    // its folder in <UserData>/mods
    bool on = true;      // no "disabled" file in it
    std::string status;  // what the launcher program says about its level patches ("" when nothing)
};

struct State {
    Page page = Page::Setup;
    bool fromGame = false;     // opened from F10 (there is a disc): Back to the game
    bool helperFound = false;  // the launcher program is beside the game: images can be set up
    bool choosing = false;     // a file or folder dialog is open (the system's, or the controller's browser)
    enum class Job { None, Disc, Extras, RemoveExtras, Mods } job = Job::None;  // what the launcher program is doing
    Job last = Job::None;      // what `error` and `note` are about (a folder choice: Disc)
    float fraction = 0.0f;     // of the work, while a job runs
    std::string progress;      // what it is doing, while a job runs
    std::string problem;       // what was wrong with the game folder at start ("" when none was set up)
    std::string error;         // why the last choice didn't work
    std::string note;          // what the last extras job wants said (some cutscenes weren't on the disc)
    bool ready = false;        // a new disc is set up: the game starts again
    // The extras now: -1 until the launcher program has counted them.
    int cutscenes = -1, xboxTextures = -1, xboxSounds = -1;
    // The mods page: the mods once the launcher program has listed them (and built their level patches).
    bool modsListed = false;
    std::vector<Mod> mods;
    std::string modsNote;    // no level patch could be applied
    std::string replaceMod;  // the zip's mod is there already: ask before replacing it
    bool working() const { return job != Job::None; }
};

State Get();

// Each Choose... opens the system's file or folder dialog for the mouse and keyboard, and the overlay's own browser
// (file_browser.h) when `pad`: the row was chosen with a controller, which can't drive the system's dialog.
// A disc image (.iso, .gcm, .ciso), then the launcher program sets it up.
void ChooseImage(bool pad);
// A folder Dolphin extracted the disc to.
void ChooseFolder(bool pad);
// A PS2 or Xbox disc image, then the launcher program copies the extras from it.
void ChooseExtrasImage(bool pad);
// Removes the PS2 and Xbox extras.
void RemoveExtras();
// The mods page: switches a mod on or off, adds one from its zip (a file dialog, as above), lists them again (the
// launcher's Refresh). Each lists the mods again, which builds their level patches.
void SwitchMod(const std::string& name, bool on);
void ChooseModZip(bool pad);
// The answer to "replace it?" (State::replaceMod).
void ReplaceMod(bool replace);
void RefreshMods();
// Leaves the page: the game starts again.
void BackToGame();

// F10 > Extras > Discs or Mods: the next start shows that page. The caller then restarts the game (GameRestart).
bool OpenPageNextStart(Page page);
// At start: the page asked for (once), or Page::Setup.
Page TakePageRequest();

// Shows the setup screen until the disc is set up or the player goes back to the game, after aurora_initialize and
// before the game's code is loaded. `problem`: GameFolder::Check's; `page`: TakePageRequest's, or Page::Setup for no
// usable disc. True when the game should start again (GameRestart). Where the game can't restart itself the screen
// stays, saying to start it again. Quitting (F10's Quit, closing the window) leaves as it does in game.
bool Run(const std::string& problem, Page page);

} // namespace GameSetup
