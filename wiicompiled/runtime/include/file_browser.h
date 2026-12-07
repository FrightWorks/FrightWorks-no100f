#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

// A file and folder browser for a controller, in place of the system's file dialog (which a pad can't drive): every
// drive is a tab, one row per folder and file, and the usual folders at the end. Modelled on the FrightWorks Launcher's
// (launcher/ControllerDialogs.cs). This is its state; settings_overlay.cpp draws it. Everything here runs on the thread
// that draws the overlay; a folder is read on a thread of its own, so a slow or gone network drive doesn't stall a frame.
namespace FileBrowser {

enum class Mode { File, Folder };

struct Entry {
    std::string name;  // UTF-8
    std::filesystem::path path;
    bool folder = false;
    std::uintmax_t size = 0;  // files
};

struct Tab {
    std::filesystem::path root;
    std::string name;   // "C:", "/", a mount's folder name
    std::string about;  // the volume's name, "Network drive", ...
    std::filesystem::path folder;  // the folder it shows now
};

struct Place {
    std::string name;  // "Downloads"
    std::filesystem::path path;
};

struct View {
    bool open = false;
    Mode mode = Mode::File;
    std::string title;                    // what is being chosen ("Choose your disc image")
    std::string what;                     // File mode: what a file is, for the rows ("disc image", "mod zip")
    std::vector<std::string> extensions;  // ".iso" ...; files with others are left out unless showAll
    bool showAll = false;
    std::vector<Tab> tabs;
    int tab = 0;
    bool loading = false;
    std::string error;           // the folder couldn't be read
    std::vector<Entry> entries;  // folders first, then files, each by name
    std::vector<Place> places;
    // Rows, in the order settings_overlay.cpp draws them: Folder mode's "Use this folder", the entries, File mode's
    // "Show all files", the places.
    int selectRow = -1;  // a row the list should select once (after a change), else -1: TakeSelectRow
};

// Opens the browser. `done` gets the chosen path (UTF-8), or nothing when the player backs out; it runs on the overlay's
// thread, after the browser has closed.
void Open(Mode mode, std::string title, std::string what, std::vector<std::string> extensions,
          std::function<void(std::optional<std::string>)> done);
// The extensions as a list: ".iso, .gcm, .ciso".
std::string ExtensionList(const View& view);
bool IsOpen();

// Each frame before drawing: takes a folder that finished reading.
void Update();
const View& Current();
int TakeSelectRow();

void StepTab(int direction);
void SelectTab(int tab);
void OpenFolder(const std::filesystem::path& folder);
void Up();
void ToggleShowAll();
// Chooses a file, or (Folder mode) a folder; closes the browser.
void Choose(const std::filesystem::path& path);
void Cancel();

// "1.4 GB"
std::string SizeText(std::uintmax_t bytes);

} // namespace FileBrowser
