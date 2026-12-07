#include "file_browser.h"

#include "runtime_config.h"
#include "runtime_log.h"

#include <SDL3/SDL_filesystem.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <memory>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <cstdlib>
#endif

namespace fs = std::filesystem;

namespace FileBrowser {
namespace {

constexpr size_t kMaxEntries = 5000;  // a folder with more shows the first ones by name

// A folder being read on its own thread.
struct Reading {
    std::mutex mutex;
    bool done = false;
    std::vector<Entry> entries;
    std::string error;
};

struct State {
    View view;
    std::function<void(std::optional<std::string>)> done;
    std::shared_ptr<Reading> reading;
    fs::path cameFrom;  // after Up: the folder to select in its parent
};

State& S() {
    static State state;
    return state;
}

fs::path g_lastFolder;  // where the last browser ended, for the next one (this run only)

std::string Lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

std::string Utf8(const fs::path& path) { return RuntimeConfigFile::PathToUtf8(path); }

// Paths compared as the system does (Windows: case doesn't count).
std::string Key(const fs::path& path) {
#if defined(_WIN32)
    return Lower(Utf8(path.lexically_normal()));
#else
    return Utf8(path.lexically_normal());
#endif
}

bool Within(const fs::path& path, const fs::path& root) {
    const std::string p = Key(path), r = Key(root);
    if (p.size() < r.size() || p.compare(0, r.size(), r) != 0) return false;
    if (p.size() == r.size() || r.back() == '/' || r.back() == '\\') return true;
    return p[r.size()] == '/' || p[r.size()] == '\\';
}

// Hidden and system folders and files (AppData, $Recycle.Bin), and the dot files (.ssh, .vscode: hidden on Linux, and
// tools' own folders on Windows).
bool Hidden(const fs::path& path) {
#if defined(_WIN32)
    if (const std::wstring name = path.filename().wstring(); !name.empty() && name[0] == L'.') return true;
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) != 0;
#else
    const std::string name = path.filename().string();
    return !name.empty() && name[0] == '.';
#endif
}

// The drives to offer as tabs: every ready one on Windows ("C:"); elsewhere / and the mounts under /media, /run/media
// and /mnt.
std::vector<Tab> Drives() {
    std::vector<Tab> tabs;
#if defined(_WIN32)
    DWORD previousMode = 0;
    SetThreadErrorMode(SEM_FAILCRITICALERRORS, &previousMode);  // an empty card reader: no "insert a disk" box
    const DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if ((mask & (1u << i)) == 0) continue;
        const wchar_t root[] = {static_cast<wchar_t>(L'A' + i), L':', L'\\', 0};
        const UINT type = GetDriveTypeW(root);
        if (type == DRIVE_UNKNOWN || type == DRIVE_NO_ROOT_DIR) continue;
        Tab tab;
        tab.root = root;
        tab.name = std::string(1, static_cast<char>('A' + i)) + ":";
        if (type == DRIVE_REMOTE) {
            // Not asked for its name: a share that's gone can take seconds to answer.
            tab.about = "Network drive";
        } else {
            wchar_t label[MAX_PATH + 1] = {};
            if (!GetVolumeInformationW(root, label, MAX_PATH + 1, nullptr, nullptr, nullptr, nullptr, 0)) continue;  // not ready
            tab.about = Utf8(fs::path(label));
            if (tab.about.empty()) tab.about = type == DRIVE_REMOVABLE ? "Removable drive" : type == DRIVE_CDROM ? "Disc drive" : "Local disk";
        }
        tab.folder = tab.root;
        tabs.push_back(std::move(tab));
    }
    SetThreadErrorMode(previousMode, nullptr);
#else
    tabs.push_back({"/", "/", "This computer", "/"});
    std::vector<fs::path> bases = {"/media", "/mnt"};
    if (const char* user = std::getenv("USER")) {
        bases.push_back(fs::path("/media") / user);
        bases.push_back(fs::path("/run/media") / user);
    }
    for (const fs::path& base : bases) {
        std::error_code ec;
        for (fs::directory_iterator it(base, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end;
             it.increment(ec)) {
            std::error_code dirEc;
            if (!it->is_directory(dirEc) || Hidden(it->path())) continue;
            if (std::any_of(bases.begin(), bases.end(), [&](const fs::path& b) { return Key(b) == Key(it->path()); })) continue;
            tabs.push_back({it->path(), it->path().filename().string(), Utf8(it->path()), it->path()});
        }
    }
#endif
    return tabs;
}

std::vector<Place> Places() {
    std::vector<Place> places;
    const std::pair<SDL_Folder, const char*> kFolders[] = {
        {SDL_FOLDER_DOWNLOADS, "Downloads"}, {SDL_FOLDER_DESKTOP, "Desktop"}, {SDL_FOLDER_DOCUMENTS, "Documents"},
        {SDL_FOLDER_HOME, "Home"}};
    for (const auto& [folder, name] : kFolders) {
        const char* path = SDL_GetUserFolder(folder);
        if (path == nullptr || *path == '\0') continue;
        const fs::path p = RuntimeConfigFile::PathFromUtf8(path);
        std::error_code ec;
        if (!fs::is_directory(p, ec)) continue;
        if (std::any_of(places.begin(), places.end(), [&](const Place& place) { return Key(place.path) == Key(p); })) continue;
        places.push_back({name, p});
    }
    return places;
}

// Reads a folder: its folders, and in File mode its files with one of `extensions` (all of them with `showAll`).
void Read(std::shared_ptr<Reading> reading, fs::path folder, Mode mode, std::vector<std::string> extensions, bool showAll) {
    std::vector<Entry> folders, files;
    std::error_code ec;
    fs::directory_iterator it(folder, fs::directory_options::skip_permission_denied, ec);
    std::string error;
    if (ec) error = "This folder can't be read: " + ec.message() + ".";
    for (fs::directory_iterator end; !ec && it != end && folders.size() + files.size() < kMaxEntries; it.increment(ec)) {
        const fs::path& path = it->path();
        if (Hidden(path)) continue;
        std::error_code typeEc;
        Entry entry;
        entry.path = path;
        entry.name = Utf8(path.filename());
        if (it->is_directory(typeEc)) {
            entry.folder = true;
            folders.push_back(std::move(entry));
        } else if (mode == Mode::File && it->is_regular_file(typeEc)) {
            const std::string extension = Lower(Utf8(path.extension()));
            if (!showAll && std::find(extensions.begin(), extensions.end(), extension) == extensions.end()) continue;
            std::error_code sizeEc;
            entry.size = it->file_size(sizeEc);
            files.push_back(std::move(entry));
        }
    }
    const auto byName = [](const Entry& a, const Entry& b) { return Lower(a.name) < Lower(b.name); };
    std::sort(folders.begin(), folders.end(), byName);
    std::sort(files.begin(), files.end(), byName);
    folders.insert(folders.end(), std::make_move_iterator(files.begin()), std::make_move_iterator(files.end()));
    std::lock_guard lock(reading->mutex);
    reading->entries = std::move(folders);
    reading->error = std::move(error);
    reading->done = true;
}

// Shows the current tab's folder: read on a thread of its own, taken by Update.
void Refresh() {
    View& view = S().view;
    if (view.tabs.empty()) return;
    view.loading = true;
    view.error.clear();
    view.entries.clear();
    auto reading = std::make_shared<Reading>();
    S().reading = reading;
    std::thread(Read, reading, view.tabs[view.tab].folder, view.mode, view.extensions, view.showAll).detach();
}

// The tab of the drive holding `path` (the longest matching root); a folder on no listed drive (a network share) gets a
// tab of its own.
int TabFor(const fs::path& path) {
    View& view = S().view;
    int best = -1;
    size_t bestLength = 0;
    for (size_t i = 0; i < view.tabs.size(); ++i) {
        const size_t length = Key(view.tabs[i].root).size();
        if (Within(path, view.tabs[i].root) && length >= bestLength) best = static_cast<int>(i), bestLength = length;
    }
    if (best >= 0) return best;
    const fs::path root = path.root_path().empty() ? path : path.root_path();
    view.tabs.push_back({root, Utf8(root), "Network folder", root});
    return static_cast<int>(view.tabs.size()) - 1;
}

void Close(std::optional<std::string> result) {
    auto done = std::move(S().done);
    S().view = {};
    S().reading.reset();
    S().done = nullptr;
    if (done) done(std::move(result));
}

} // namespace

void Open(Mode mode, std::string title, std::string what, std::vector<std::string> extensions,
          std::function<void(std::optional<std::string>)> done) {
    if (S().view.open) Close(std::nullopt);
    View& view = S().view;
    view = {};
    view.open = true;
    view.mode = mode;
    view.title = std::move(title);
    view.what = std::move(what);
    for (std::string& extension : extensions) extension = Lower(extension);
    view.extensions = std::move(extensions);
    view.tabs = Drives();
    view.places = Places();
    S().done = std::move(done);
    S().cameFrom.clear();
    // Where the last one ended, else Downloads, else the first place or drive.
    std::error_code ec;
    fs::path start = g_lastFolder;
    if (start.empty() || !fs::is_directory(start, ec)) start = view.places.empty() ? fs::path() : view.places.front().path;
    if (start.empty() && !view.tabs.empty()) start = view.tabs.front().root;
    RT_LOGF(RT_TAG_RUNTIME, "browser: opened (%zu drives) at %s\n", view.tabs.size(), Utf8(start).c_str());
    if (start.empty()) {
        view.error = "No drives were found.";
        return;
    }
    OpenFolder(start);
}

bool IsOpen() { return S().view.open; }

void Update() {
    View& view = S().view;
    const std::shared_ptr<Reading> reading = S().reading;
    if (!view.open || reading == nullptr) return;
    std::lock_guard lock(reading->mutex);
    if (!reading->done) return;
    view.entries = std::move(reading->entries);
    view.error = std::move(reading->error);
    view.loading = false;
    S().reading.reset();
    // Rows (settings_overlay.cpp draws them in this order): Folder mode's "Use this folder", then the entries.
    const int first = view.mode == Mode::Folder ? 1 : 0;
    view.selectRow = first;
    for (size_t i = 0; i < view.entries.size(); ++i) {
        if (!S().cameFrom.empty() && Key(view.entries[i].path) == Key(S().cameFrom)) {
            view.selectRow = first + static_cast<int>(i);
            break;
        }
    }
    S().cameFrom.clear();
}

const View& Current() { return S().view; }

int TakeSelectRow() { return std::exchange(S().view.selectRow, -1); }

void StepTab(int direction) {
    View& view = S().view;
    if (view.tabs.size() < 2) return;
    const int count = static_cast<int>(view.tabs.size());
    SelectTab(((view.tab + direction) % count + count) % count);
}

void SelectTab(int tab) {
    View& view = S().view;
    if (tab < 0 || tab >= static_cast<int>(view.tabs.size())) return;
    view.tab = tab;
    S().cameFrom.clear();
    Refresh();
}

void OpenFolder(const fs::path& folder) {
    View& view = S().view;
    if (!view.open) return;
    // "C:\Users\me\Downloads\" (SDL's user folders end in a separator) is "C:\Users\me\Downloads"; a drive's root keeps it.
    fs::path normal = folder.lexically_normal();
    if (normal.filename().empty() && normal != normal.root_path()) normal = normal.parent_path();
    const int tab = TabFor(normal);
    view.tab = tab;
    view.tabs[tab].folder = normal;
    Refresh();
}

void Up() {
    View& view = S().view;
    if (!view.open || view.tabs.empty()) return;
    Tab& tab = view.tabs[view.tab];
    if (Key(tab.folder) == Key(tab.root)) return;
    const fs::path parent = tab.folder.parent_path();
    if (parent.empty() || Key(parent) == Key(tab.folder)) return;
    S().cameFrom = tab.folder;
    tab.folder = parent;
    Refresh();
}

void ToggleShowAll() {
    View& view = S().view;
    view.showAll = !view.showAll;
    S().cameFrom.clear();
    Refresh();
}

void Choose(const fs::path& path) {
    if (!S().view.open) return;
    g_lastFolder = path.parent_path().empty() ? path : path.parent_path();
    RT_LOGF(RT_TAG_RUNTIME, "browser: chose %s\n", Utf8(path).c_str());
    Close(Utf8(path));
}

void Cancel() {
    if (!S().view.open) return;
    RT_LOGF(RT_TAG_RUNTIME, "browser: cancelled\n");
    Close(std::nullopt);
}

std::string ExtensionList(const View& view) {
    std::string list;
    for (const std::string& extension : view.extensions) list += (list.empty() ? "" : ", ") + extension;
    return list;
}

std::string SizeText(std::uintmax_t bytes) {
    const char* const kUnits[] = {"bytes", "KB", "MB", "GB", "TB"};
    double value = static_cast<double>(bytes);
    int unit = 0;
    while (value >= 1024.0 && unit < 4) value /= 1024.0, ++unit;
    char text[32];
    std::snprintf(text, sizeof(text), unit == 0 ? "%.0f %s" : "%.1f %s", value, kUnits[unit]);
    return text;
}

} // namespace FileBrowser
