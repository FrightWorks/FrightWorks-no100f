// Dev menu (F8) for Scooby-Doo! Night of 100 Frights: teleport to any scene, save spots and go back to them,
// god mode, player stats, monsters off, power-ups on/off, free camera, texture finder. Only with [game] dev_tools = true (launcher: Extras >
// Developer tools); otherwise it reserves no memory and ignores F3 (video, no100f_recorder), F7 and F8.
//
// Scene switch: the game travels through a portal by setting the current scene's pending portal ([scene+0x70]);
// the scene update (0x800CEB30) then fades out and the switch handler (0x800ACD30, state 0xB/5) reads the portal's
// asset (+0x08 camera ID, +0x0C spawn marker ID, +0x10 yaw in degrees, +0x14 scene ID) and loads that scene.
// The menu writes its own portal + asset into a reserved MEM1 page and sets the pending portal. Marker 0 = the
// scene's own start position; the yaw always overrides the player asset's (0x800ACFC4).
//
// Spot teleport (same scene): what the scene setup does at spawn (0x800AD02C): player model matrix pos, player frame
// pos, camera follow target (0x8001E938). A spot in another scene switches first, then teleports once the new scene
// has been in play for a few frames.
//
// God mode: TakeDamage from sd2.ini (globals + 0x824) is read on every hit (0x8005A430 only subtracts the damage from
// health +0x2E8 when it's nonzero); the menu holds it at 0. Scooby is tinted green through his RpGeometry flag 0x40
// (MODULATEMATERIALCOLOR, geometry = [[instance+0x10]+0x18] +8) and material colours (+4), restored when it's turned off.
//
// Monsters: base type 0x02 (NPC) entities in the scene list. Off = update function (+0x30) cleared, which the scene loop
// skips, and the entity parked off-map like mkhip.py does. Names come from the scene HIP's ADBG records on the disc.
//
// Everything runs on the game thread (settings_overlay::Draw is called from the GXCopyDisp HLE).
#include "no100f_devmenu.h"
#include "no100f_devmenu_state.h"
#include "no100f_devmenu_progress.h"
#include "no100f_game_state.h"
#include "no100f_light_textures.h"
#include "no100f_recorder.h"
#include "no100f_resources.h"
#include "no100f_speedrun.h"
#include "build_info.h"
#include "overlay_theme.h"

#include <aurora/aurora.h>
#include <aurora/gfx.h>
#include <imgui.h>

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstring>
#include <cctype>
#include <cmath>
#include <cfloat>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <SDL3/SDL.h>
#include <aurora/window_owner_sdl.hpp>
#include <dolphin/pad.h>

#include "abi_bridge.h"
#include "hle_stubs.h"
#include "memory.h"
#include "ppc_runtime.h"
#include "recomp_mod_loader.h"
#include "runtime_config.h"

extern "C" void func_8016A300(CpuContext* ctx);  // the game's RwFrameUpdateObjects
extern "C" void func_80045AC8(CpuContext* ctx);
extern "C" void func_8001C1C4(CpuContext* ctx);
extern "C" void func_80048B2C(CpuContext* ctx);
extern "C" void func_800D5150(CpuContext* ctx);
extern "C" void func_8004C968(CpuContext* ctx);
extern "C" void func_8005A0A8(CpuContext* ctx);
extern "C" void func_8005A310(CpuContext* ctx);  // the game's player hurt: r3 the attacker entity (or 0), r4 1
extern "C" void No100f_CutsceneRequestStart(uint32_t manager);  // hle/no100f_cutscene.cpp

// hle/storage/dvd.cpp: a whole disc file as the game would read it (a mod's copy wins).
bool ReadDvdFileForHost(const std::string& dvdPath, std::vector<uint8_t>& out);

namespace no100f_devmenu {
namespace {

constexpr uint32_t kSceneCurPtr = 0x80245CF4u;     // globals (0x80245190) + 0xB64: current scene
constexpr uint32_t kPlayerFramePtr = 0x802453C8u;    // globals + 0x238: player entity frame (matrix first, pos at +0x30)
constexpr uint32_t kPlayerModelPtr = 0x802453B4u;  // globals + 0x224: player model instance, [+0x20] = its matrix
constexpr uint32_t kGameMode = no100f_game_state::kModeAddress;
constexpr uint32_t kGameState = no100f_game_state::kStateAddress;
constexpr uint32_t kCameraTarget = 0x801BD0A0u;    // camera follow target: current (+0), previous (+0xC)
constexpr uint32_t kAreaTable = 0x801D6428u;       // 13 x 16: name, letter << 24, index, 0
constexpr uint32_t kLevelTable = 0x801D651Cu;      // 36-byte entries: title, index, snacks, snacks, tokens, 4 scene IDs
constexpr uint32_t kTakeDamage = 0x802459B4u;      // globals + 0x824: sd2.ini TakeDamage
// Cutscene manager pointer (globals + 0x860): set while a recorded cutscene plays (h001 intro), null in play.
constexpr uint32_t kCutsceneMgr = 0x802459F0;
// globals + 0x3B0: 1 while the player has control; 0 during a recorded cutscene or an in-world camera pan (i001 key).
constexpr uint32_t kPlayerControl = no100f_game_state::kPlayerControlAddress;
constexpr uint32_t kGodTint = 0x78FF78FFu;         // material colour RGBA while god mode is on
constexpr uint8_t kNpcBaseType = 0x02;

constexpr uint32_t kReserveStart = 0x816FF000u;    // below __ArenaHi (0x81700000); lowers the arena by one page
constexpr uint32_t kFakePortal = kReserveStart;
constexpr uint32_t kFakePortalAsset = kReserveStart + 0x40u;

const bool kReserved = [] {
    if (!RuntimeConfigFile::DevTools()) return false;
    RecompMod::RegisterMemoryReservation(kReserveStart, kReserveStart + 0x1000u, "NO100F dev menu portal");
    return true;
}();

struct Scene {
    uint32_t id = 0;
    std::string label;  // "i004  part 1/3"
};
struct Level {
    std::string title;  // "20. Mind Your Manors!  [1st Floor]"
    std::vector<Scene> scenes;
};
struct Spot {
    uint32_t scene = 0;
    float x = 0, y = 0, z = 0, yaw = 0;
    std::string name;
    bool cam = false;  // saved with the free camera on: its pose comes back with the spot
    float cx = 0, cy = 0, cz = 0, cyaw = 0, cpitch = 0;
};

bool g_open = false;
bool g_focused = false;  // the menu window has focus: game input is held (click the game to move with the menu open)
bool g_focusOnOpen = false;  // opened with LB: give the menu focus, so the pad moves in it
std::vector<Level> g_levels;
std::vector<Spot> g_spots;
bool g_spotsLoaded = false;
bool g_thisSceneOnly = true;
char g_newSpotName[64] = "";
std::string g_status;
GalleryRules g_galleryRules;
SnackConfirmation g_snackConfirmation;
uint32_t g_playerEditScene = 0, g_playerEditSceneId = 0;
bool g_playerInputsReady = false;
int g_healthInput = 3, g_snacksInput = 0, g_snackAreaInput = 0, g_snackArea = 1;

// A spot in another scene: teleport after the switch, once the scene has been in play for kSettleFrames.
constexpr int kSettleFrames = 15;
constexpr int kPendingTimeoutFrames = 60 * 60;
bool g_pendingSpot = false;
Spot g_pending;
int g_pendingSettle = 0, g_pendingAge = 0;
SceneRequest g_sceneRequest;  // queued scene change (scene list, spots in another scene)
SkipRequest g_skipRequest;    // "Skip" button / skip command
bool g_skipPressed = false;
uint32_t g_skipMode = 0, g_skipState = 0, g_skipManager = 0;  // the sequence the skip was asked for
uint16_t g_skipButtons = 0;
bool IsPlayable(uint32_t id);

bool g_god = false;
uint32_t g_takeDamageSaved = 1;
std::map<uint32_t, uint32_t> g_tintSaved;  // geometry flags / material colour address -> original word

// Entity: +0x10 asset, +0x2C model instance list (+0 next, +0x20 matrix), +0x30 update, +0x40 frame (pos +0x30,
// previous pos +0x80), +0x4C bound centre.
struct Monster {
    uint32_t base = 0, asset = 0;
    std::string name;
    bool off = false;
    uint32_t update = 0;
    std::vector<std::pair<uint32_t, uint32_t>> saved;  // position word address, original value
};
std::vector<Monster> g_monsters;
uint32_t g_monSceneId = 0, g_monList = 0, g_monCount = 0;
bool g_allMonstersOff = false;
uint32_t g_namesSceneId = 0;
std::map<uint32_t, std::string> g_npcNames;  // NPC asset ID -> name

float ReadF(uint32_t a) { return Memory::ReadFloat32(a); }
void WriteF(uint32_t a, float v) { Memory::WriteFloat32(a, v); }

uint32_t Read32Or0(uint32_t a) {
    uint32_t v = 0;
    return Memory::TryRead32(a, v) ? v : 0;
}
bool IsGuestPtr(uint32_t p) { return p >= 0x80000000u && p < 0x81800000u; }

std::string CStr(uint32_t addr, size_t max = 64) {
    std::string s;
    for (size_t i = 0; i < max && IsGuestPtr(addr + static_cast<uint32_t>(i)); ++i) {
        const uint8_t c = Memory::Read8(addr + static_cast<uint32_t>(i));
        if (!c) break;
        s.push_back(c < 0x80 ? static_cast<char>(c) : '?');
    }
    return s;
}

std::string IdString(uint32_t id) {
    std::string s(4, ' ');
    for (int i = 0; i < 4; ++i) s[i] = static_cast<char>(id >> (24 - 8 * i));
    return s;
}
uint32_t IdFromString(const std::string& s) {
    uint32_t id = 0;
    for (int i = 0; i < 4; ++i) id = (id << 8) | static_cast<uint8_t>(i < static_cast<int>(s.size()) ? std::toupper(s[i]) : ' ');
    return id;
}
std::string Lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

void LoadLevels() {
    if (!g_levels.empty()) return;
    std::string areas[128];
    for (uint32_t a = kAreaTable; a < kAreaTable + 13 * 16; a += 16) {
        const uint32_t letter = Read32Or0(a + 4) >> 24;
        if (letter < 128) areas[letter] = CStr(Read32Or0(a));
    }
    for (uint32_t a = kLevelTable;; a += 36) {
        const uint32_t title = Read32Or0(a), index = Read32Or0(a + 4);
        if (!IsGuestPtr(title) || index != g_levels.size() + 1) break;
        Level level;
        std::vector<uint32_t> ids;
        for (uint32_t k = 0; k < 4; ++k)
            if (const uint32_t id = Read32Or0(a + 20 + 4 * k)) ids.push_back(id);
        char head[160];
        const uint32_t letter = ids.empty() ? 0 : ids[0] >> 24;
        std::snprintf(head, sizeof head, "%u. %s  [%s]", index, CStr(title).c_str(),
                      letter < 128 ? areas[letter].c_str() : "?");
        level.title = head;
        for (size_t k = 0; k < ids.size(); ++k) {
            if (ids[k] == IdFromString("R006")) continue;  // listed in the table, not on the disc
            char label[64];
            std::snprintf(label, sizeof label, "%s  part %zu/%zu", Lower(IdString(ids[k])).c_str(), k + 1, ids.size());
            level.scenes.push_back({ids[k], label});
        }
        g_levels.push_back(std::move(level));
    }
    g_levels.push_back({"Other", {{IdFromString("S006"), "s006  ending"}}});
}

std::string SceneName(uint32_t id) {
    LoadLevels();
    for (const Level& level : g_levels)
        for (const Scene& scene : level.scenes)
            if (scene.id == id) return level.title + "  " + scene.label;
    return Lower(IdString(id));
}

std::filesystem::path SpotsPath() { return RuntimeConfigFile::ApplicationDataDirectory() / "devmenu_spots.txt"; }

void LoadSpots() {
    if (g_spotsLoaded) return;
    g_spotsLoaded = true;
    std::ifstream in(SpotsPath());
    for (std::string line; std::getline(in, line);) {
        std::istringstream ss(line);
        std::string scene;
        Spot s;
        if (!(ss >> scene >> s.x >> s.y >> s.z >> s.yaw)) continue;
        s.scene = IdFromString(scene);
        std::getline(ss >> std::ws, s.name);
        // optional free camera pose before the name: cam=x,y,z,yaw,pitch
        if (s.name.rfind("cam=", 0) == 0 &&
            std::sscanf(s.name.c_str(), "cam=%f,%f,%f,%f,%f", &s.cx, &s.cy, &s.cz, &s.cyaw, &s.cpitch) == 5) {
            s.cam = true;
            const size_t sp = s.name.find(' ');
            s.name = sp == std::string::npos ? "" : s.name.substr(sp + 1);
        }
        g_spots.push_back(s);
    }
}

void SaveSpots() {
    std::ofstream out(SpotsPath(), std::ios::trunc);
    for (const Spot& s : g_spots) {
        char b[224];
        int n = std::snprintf(b, sizeof b, "%s %.3f %.3f %.3f %.4f ", IdString(s.scene).c_str(), s.x, s.y, s.z, s.yaw);
        if (s.cam)
            std::snprintf(b + n, sizeof b - n, "cam=%.3f,%.3f,%.3f,%.4f,%.4f ", s.cx, s.cy, s.cz, s.cyaw, s.cpitch);
        out << b << s.name << "\n";
    }
}

uint32_t CurrentScenePtr() {
    const uint32_t scene = Read32Or0(kSceneCurPtr);
    return IsGuestPtr(scene) ? scene : 0;
}
bool InPlay();
uint32_t CurrentSceneId();

// Reimagined experiment: the file's entity moves ("move ID X Y Z [YAW]", ID in hex, YAW in degrees, 0 = facing +z).
// While Reimagined is on and the game is in play, the entity's frame is held there every frame (its AI does not
// move it back); turned off, or before the file is reloaded, it goes back to where it was when first moved.
struct ReimaginedMove {
    uint32_t id = 0;
    float pos[3] = {};
    bool hasYaw = false;
    float yaw = 0.f;
    uint32_t scene = 0;
    uint32_t base = 0;
    bool moved = false;
    std::vector<uint32_t> mats;      // the frame's matrix and each model instance's (+0x2C list, matrix +0x20)
    std::vector<float> original;     // 12 floats per matrix
    // "shift ID DX DY DZ": a trigger moved by an offset: the position and box in its asset (+0x1C, +0x50 min,
    // +0x5C max) and any copy of them in the entity (its bound).
    bool shift = false;
    std::vector<uint32_t> floats;    // addresses of the x, y, z floats moved
    std::vector<float> floatOriginal;
};

// The floats a shift moves: the asset's position and box, and every copy of one of those points in the entity.
void FindShiftFloats(ReimaginedMove& m) {
    m.floats.clear();
    const uint32_t asset = Read32Or0(m.base + 0x10);
    if (!IsGuestPtr(asset) || Read32Or0(asset) != m.id) return;
    std::vector<std::array<float, 3>> points;
    for (const uint32_t off : {0x1Cu, 0x50u, 0x5Cu}) {
        for (uint32_t k = 0; k < 3; ++k) m.floats.push_back(asset + off + k * 4);
        points.push_back({ReadF(asset + off), ReadF(asset + off + 4), ReadF(asset + off + 8)});
    }
    for (uint32_t off = 0x14; off + 12 <= 0x200; off += 4) {
        const uint32_t a = m.base + off;
        for (const auto& pt : points) {
            if (std::abs(ReadF(a) - pt[0]) < 1e-4f && std::abs(ReadF(a + 4) - pt[1]) < 1e-4f &&
                std::abs(ReadF(a + 8) - pt[2]) < 1e-4f) {
                for (uint32_t k = 0; k < 3; ++k) m.floats.push_back(a + k * 4);
                off += 8;
                break;
            }
        }
    }
}

// The matrices that place an entity: its frame's (+0x40) and its model instances' (they aren't rebuilt from the frame
// while the entity stands still, so both are written).
std::vector<uint32_t> EntityMatrices(uint32_t base) {
    std::vector<uint32_t> mats;
    const uint32_t frame = Read32Or0(base + 0x40);
    if (IsGuestPtr(frame)) mats.push_back(frame);
    uint32_t inst = Read32Or0(base + 0x2C);
    for (int n = 0; IsGuestPtr(inst) && n < 16; ++n, inst = Read32Or0(inst)) {
        const uint32_t m = Read32Or0(inst + 0x20);
        if (IsGuestPtr(m) && m != frame) mats.push_back(m);
    }
    return mats;
}
std::vector<ReimaginedMove> g_reimaginedMoves;
bool g_reimaginedMovesLoaded = false;
// Reimagined's campfire ("fire X Y Z [SIZE ...]" in the light file, drawn by aurora): its ring of rocks stops Scooby
// unless he jumps over it, and its flames hurt him (UpdateCampfire).
struct ReimaginedFire {
    bool on = false;
    float x = 0, y = 0, z = 0, size = 0.6f;
};
ReimaginedFire g_reimaginedFire;

// Reimagined "moontex KEY FILE": the level file's texture assets (RWTX) go to aurora, which finds the texture there
// when no pack or Xbox texture has it.
void AddReimaginedTextureSource(const std::string& file) {
    std::vector<uint8_t> hip;
    if (!ReadDvdFileForHost(file, hip)) {
        RT_LOGF(RT_TAG_RUNTIME, "[devmenu] reimagined: cannot read %s\n", file.c_str());
        return;
    }
    const auto be32 = [&](size_t o) {
        return (uint32_t(hip[o]) << 24) | (uint32_t(hip[o + 1]) << 16) | (uint32_t(hip[o + 2]) << 8) | hip[o + 3];
    };
    size_t added = 0;
    for (size_t p = 0; p + 24 <= hip.size(); ++p) {
        if (std::memcmp(hip.data() + p, "AHDR", 4) != 0) continue;
        const uint32_t type = be32(p + 12), off = be32(p + 16), size = be32(p + 20);
        if (type == 0x52575458u /* RWTX */ && size != 0 && off < hip.size() && size <= hip.size() - off) {
            aurora_add_texture_source(hip.data() + off, size);
            ++added;
        }
    }
    RT_LOGF(RT_TAG_RUNTIME, "[devmenu] reimagined: %zu texture assets from %s\n", added, file.c_str());
}

// Reimagined's light file: NO100F_REIMAGINED (or NO100F_RELIGHT) when set (test runs: that file for every level), else
// this level's reimagined/<level>.txt beside the game, when there is one.
std::string g_reimaginedLevel;
std::string g_reimaginedPath;

std::string ReimaginedFileFor(const std::string& level) {
    const char* env = std::getenv("NO100F_REIMAGINED");
    if (env == nullptr || *env == '\0') env = std::getenv("NO100F_RELIGHT");
    if (env != nullptr && *env != '\0') return env;
    if (level.empty()) return {};
    const auto dir = RuntimeConfigFile::ExecutableDirectory();
    if (!dir) return {};
    const auto file = *dir / "reimagined" / (level + ".txt");
    std::error_code error;
    return std::filesystem::is_regular_file(file, error) ? file.string() : std::string{};
}

void LoadReimaginedMoves() {
    g_reimaginedMoves.clear();
    g_reimaginedMovesLoaded = true;
    g_reimaginedFire = {};
    aurora_clear_texture_sources();
    if (g_reimaginedPath.empty()) return;
    // common.txt beside the level's file first (what every level shares; aurora reads it the same way)
    std::string text;
    const std::filesystem::path level(g_reimaginedPath);
    const auto shared = level.parent_path() / "common.txt";
    std::error_code error;
    for (const auto& file : {shared, level}) {
        if (file == shared && (level.filename() == "common.txt" || !std::filesystem::is_regular_file(shared, error)))
            continue;
        std::ifstream f(file);
        text.append(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()).push_back('\n');
    }
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) {
        std::istringstream ls(line.substr(0, line.find('#')));
        std::string word, id;
        ReimaginedMove m;
        if (!(ls >> word >> id)) continue;
        if (word == "moontex") {
            std::string file;
            if (ls >> file) AddReimaginedTextureSource(file);
            continue;
        }
        if (word == "fire") {  // "fire X Y Z [SIZE [INTENSITY]]": X is already in `id`
            ReimaginedFire fire;
            fire.x = std::strtof(id.c_str(), nullptr);
            if (ls >> fire.y >> fire.z) {
                fire.on = true;
                if (float size = 0; ls >> size) fire.size = std::max(size, 0.05f);
                g_reimaginedFire = fire;
            }
            continue;
        }
        if ((word != "move" && word != "shift") || !(ls >> m.pos[0] >> m.pos[1] >> m.pos[2])) continue;
        m.shift = word == "shift";
        m.id = static_cast<uint32_t>(std::strtoul(id.c_str(), nullptr, 16));
        m.hasYaw = static_cast<bool>(ls >> m.yaw);
        g_reimaginedMoves.push_back(m);
    }
    RT_LOGF(RT_TAG_RUNTIME, "[devmenu] reimagined: %zu entity moves\n", g_reimaginedMoves.size());
}

void RestoreReimaginedMove(ReimaginedMove& m) {
    if (m.shift) {
        if (m.moved)
            for (size_t i = 0; i < m.floats.size(); ++i) WriteF(m.floats[i], m.floatOriginal[i]);
        m.moved = false;
        return;
    }
    if (m.moved)
        for (size_t i = 0; i < m.mats.size(); ++i)
            for (uint32_t k = 0; k < 12; ++k) WriteF(m.mats[i] + (k / 3) * 0x10 + (k % 3) * 4, m.original[i * 12 + k]);
    if (m.moved && m.base) {
        const uint32_t frame = Read32Or0(m.base + 0x40);
        if (IsGuestPtr(frame) && !m.original.empty())
            for (uint32_t k = 0; k < 3; ++k) WriteF(frame + 0x80 + k * 4, m.original[9 + k]);
    }
    m.moved = false;
}

void ReloadReimaginedMoves() {
    for (auto& m : g_reimaginedMoves) RestoreReimaginedMove(m);
    LoadReimaginedMoves();
}

// Whether Reimagined is on for this run: from [game] reimagined, or on for a test run's NO100F_REIMAGINED, until F10's
// row or the dev menu's "reimagined 0|1" switches it. Kept here, not read back from aurora: aurora says -1 in a level
// without a file, which says nothing about on or off.
bool StartsReimagined() {
    const char* env = std::getenv("NO100F_REIMAGINED");
    const bool test = (env != nullptr && *env != '\0') || std::getenv("NO100F_RELIGHT") != nullptr;
    return test || RuntimeConfigFile::Reimagined();
}
bool g_reimaginedOn = false;
bool g_reimaginedStarted = false;

void UpdateReimagined() {
    if (!g_reimaginedStarted) {
        g_reimaginedStarted = true;
        g_reimaginedOn = StartsReimagined();
        aurora_set_reimagined_quality(RuntimeConfigFile::ReimaginedQuality());
        aurora_set_reimagined(g_reimaginedOn ? 1 : 0);
    }
    // Each level its own file: a new level's is read once its scene is there (between levels the last one stays).
    if (const uint32_t id = CurrentSceneId(); id != 0) {
        const std::string level = Lower(IdString(id));
        if (level != g_reimaginedLevel || !g_reimaginedMovesLoaded) {
            g_reimaginedLevel = level;
            const std::string path = ReimaginedFileFor(level);
            if (path != g_reimaginedPath || !g_reimaginedMovesLoaded) {
                for (auto& m : g_reimaginedMoves) RestoreReimaginedMove(m);
                g_reimaginedPath = path;
                aurora_set_reimagined_file(path.c_str());
                LoadReimaginedMoves();
                RT_LOGF(RT_TAG_RUNTIME, "[devmenu] reimagined: %s for %s\n", path.empty() ? "no file" : path.c_str(),
                        level.c_str());
            }
        }
    }
    if (!g_reimaginedMovesLoaded) return;
    if (g_reimaginedMoves.empty()) return;
    const bool on = aurora_get_reimagined() == 1;
    const uint32_t scene = CurrentScenePtr();
    for (auto& m : g_reimaginedMoves) {
        if (m.scene != scene) {  // another level (or none): its entities are gone
            m.scene = scene;
            m.base = 0;
            m.moved = false;
        }
        if (!scene || !InPlay()) continue;
        if (m.base == 0) {
            const uint32_t list = Read32Or0(scene + 0x78), count = Read32Or0(scene + 0x74);
            for (uint32_t i = 0; IsGuestPtr(list) && i < count && i < 4000; ++i) {
                const uint32_t base = Read32Or0(list + i * 4);
                if (IsGuestPtr(base) && Read32Or0(base) == m.id) {
                    m.base = base;
                    break;
                }
            }
            if (m.base == 0) continue;
        }
        if (m.shift) {
            if (!on) {
                RestoreReimaginedMove(m);
                continue;
            }
            if (!m.moved) {
                FindShiftFloats(m);
                m.floatOriginal.clear();
                for (const uint32_t a : m.floats) m.floatOriginal.push_back(ReadF(a));
                m.moved = true;
                RT_LOGF(RT_TAG_RUNTIME, "[devmenu] reimagined: shift %08X moves %zu points\n", m.id,
                        m.floats.size() / 3);
            }
            for (size_t i = 0; i < m.floats.size(); ++i) WriteF(m.floats[i], m.floatOriginal[i] + m.pos[i % 3]);
            continue;
        }
        const uint32_t frame = Read32Or0(m.base + 0x40);
        if (!IsGuestPtr(frame)) continue;
        if (!on) {
            RestoreReimaginedMove(m);
            continue;
        }
        if (!m.moved) {
            m.mats = EntityMatrices(m.base);
            m.original.assign(m.mats.size() * 12, 0.f);
            for (size_t i = 0; i < m.mats.size(); ++i)
                for (uint32_t k = 0; k < 12; ++k) m.original[i * 12 + k] = ReadF(m.mats[i] + (k / 3) * 0x10 + (k % 3) * 4);
            m.moved = true;
        }
        for (size_t i = 0; i < m.mats.size(); ++i) {
            const uint32_t mat = m.mats[i];
            if (m.hasYaw) {  // rows right, up, at; their lengths (scale) kept
                const float a = m.yaw * 3.14159265f / 180.0f, s = std::sin(a), c = std::cos(a);
                const float rows[3][3] = {{c, 0.f, -s}, {0.f, 1.f, 0.f}, {s, 0.f, c}};
                for (uint32_t r = 0; r < 3; ++r) {
                    const float* o = m.original.data() + i * 12 + r * 3;
                    const float len = std::sqrt(o[0] * o[0] + o[1] * o[1] + o[2] * o[2]);
                    for (uint32_t k = 0; k < 3; ++k) WriteF(mat + r * 0x10 + k * 4, rows[r][k] * len);
                }
            }
            for (uint32_t k = 0; k < 3; ++k) WriteF(mat + 0x30 + k * 4, m.pos[k]);
        }
        for (uint32_t k = 0; k < 3; ++k) WriteF(frame + 0x80 + k * 4, m.pos[k]);  // previous position: no blur/lerp
    }
}

uint32_t CurrentSceneId() {
    const uint32_t scene = CurrentScenePtr();
    return scene ? Read32Or0(scene + 0x6C) : 0;
}
bool CutscenePlaying() { return Read32Or0(kCutsceneMgr) != 0; }
bool InPlay() { return Read32Or0(kGameMode) == 0xB && Read32Or0(kGameState) == 1 && CurrentScenePtr(); }

// The entity in this scene with that asset ID (an entity's first word), or 0.
uint32_t FindEntity(uint32_t id) {
    const uint32_t scene = CurrentScenePtr();
    const uint32_t list = scene ? Read32Or0(scene + 0x78) : 0, count = scene ? Read32Or0(scene + 0x74) : 0;
    for (uint32_t i = 0; IsGuestPtr(list) && i < count && i < 4000; ++i) {
        const uint32_t base = Read32Or0(list + i * 4);
        if (IsGuestPtr(base) && Read32Or0(base) == id) return base;
    }
    return 0;
}

// An entity named in a command: its asset name as in the level file (spaces allowed) or its ID in hex (0x...).
uint32_t EntityIdFromText(const std::string& text) {
    if (text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X'))
        return static_cast<uint32_t>(std::strtoul(text.c_str() + 2, nullptr, 16));
    return no100f_speedrun::AssetId(text);
}

// Passes an event to an entity through the game's own event function (0x80048B2C: from, to, event), as a link would:
// the entity reacts and its links for that event run.
bool SendEntityEvent(uint32_t base, uint32_t event) {
    CpuContext* current = TryGetCpuContext();
    if (!current || !IsGuestPtr(base)) return false;
    CpuContext call = *current;
    CpuContextScope scope(&call);
    call.gpr[3] = call.gpr[4] = base;
    call.gpr[5] = event;
    func_80048B2C(&call);
    return true;
}
bool ProgressRead(uint32_t address, uint32_t& value) {
    return GuestRange(address, 4) && Memory::TryRead32(address, value);
}

ProgressAvailability ProgressState() {
    const uint32_t scene = CurrentScenePtr();
    uint32_t portal = 0, movie = 0, control = 0;
    const bool readable = scene && ProgressRead(scene + 0x70, portal) &&
                          ProgressRead(no100f_game_state::kMovieAddress, movie) &&
                          ProgressRead(kPlayerControl, control);
    const CpuContext* context = TryGetCpuContext();
    const bool safeContext = context && context->gpr[1] >= 0x80001000u &&
                             GuestRange(context->gpr[1] - 0x1000, 0x1020) &&
                             Memory::Contains(context->gpr[1] - 0x1000, 0x1020);
    return {no100f_game_state::g_diagnosticLayoutVerified.load(), readable && InPlay(),
            CutscenePlaying(), movie != 0, control == 1,
            portal != 0 || g_pendingSpot || g_sceneRequest.Active(), safeContext};
}

struct GallerySnapshot {
    std::array<uint32_t, kGalleryConditionCount> bases{};
    bool pictures = false, movies = false;
    const char* reason = nullptr;
};

GallerySnapshot ReadGallery() {
    GallerySnapshot result;
    if (!no100f_game_state::g_diagnosticLayoutVerified.load()) {
        result.reason = "Unsupported executable layout.";
        return result;
    }
    const uint32_t scene = CurrentScenePtr();
    uint32_t count, list;
    if (!InPlay() || CurrentSceneId() != kGalleryScene || !ProgressRead(scene + 0x74, count) ||
        count == 0 || count > 4000 || !ProgressRead(scene + 0x78, list) || !GuestRange(list, count * 4)) {
        result.reason = "Requires the loaded H003 gallery scene.";
        return result;
    }
    std::map<uint32_t, uint32_t> objects;
    if (!ReadSceneObjects(ProgressRead, list, count, objects)) {
        result.reason = "Unreadable/ambiguous gallery scene objects.";
        return result;
    }
    const auto find = [&](uint32_t id) {
        const auto it = objects.find(id);
        return it == objects.end() ? 0u : it->second;
    };
    result.pictures = result.movies = true;
    for (size_t i = 0; i < result.bases.size(); ++i) {
        const auto spec = ConditionAt(i);
        if (!ValidateCondition(ProgressRead, find, spec, result.bases[i])) {
            (spec.section == GallerySection::Pictures ? result.pictures : result.movies) = false;
        }
    }
    if (!result.pictures || !result.movies)
        result.reason = "Missing or modified gallery condition/link schema; affected section unavailable.";
    return result;
}

void ObserveGallery() {
    const uint32_t scene = CurrentScenePtr(), id = CurrentSceneId(), mode = Read32Or0(kGameMode);
    const bool loading = mode == 11 && Read32Or0(kGameState) == 5;
    g_galleryRules.Observe(scene, id, mode, scene != 0 && !loading &&
                          no100f_game_state::g_diagnosticLayoutVerified.load());
}

uint32_t NaturalCondition(uint32_t base) {
    CpuContext call = *TryGetCpuContext();
    CpuContextScope scope(&call);
    call.gpr[3] = base;
    func_80045AC8(&call);
    return static_cast<uint32_t>(call.gpr[3]);
}

std::string WarpReadout() {
    if (!no100f_game_state::g_diagnosticLayoutVerified.load()) return "warps unavailable: unsupported executable layout";
    std::array<uint32_t, 26> flags{};
    if (!ReadWarps(ProgressRead, flags)) return "warps unavailable: unreadable/modified table or non-boolean flag";
    std::string text = "warp discovery:";
    for (size_t i = 0; i < flags.size(); ++i)
        text += " " + Lower(IdString(kWarpScenes[i])) + "=" + std::to_string(flags[i]);
    return text;
}

std::string ChangeWarp(size_t index, bool enabled) {
    if (const char* reason = ProgressState().Reason()) return std::string("warp rejected: ") + reason;
    uint32_t before = 0;
    const bool changed = WriteWarp(ProgressRead, [index](uint32_t address, uint32_t value) {
        if (value == 1) {
            CpuContext call = *TryGetCpuContext();
            CpuContextScope scope(&call);
            call.gpr[3] = static_cast<uint32_t>(index);
            func_8004C968(&call);
            return true;
        }
        return Memory::TryWrite32(address, value);
    }, index, enabled, before);
    if (!changed) return "warp failed: invalid table/index/value or write/readback failure; inspect live flags.";
    return "warp " + Lower(IdString(kWarpScenes[index])) + " " + std::to_string(before) + " -> " +
           (enabled ? "1" : "0") + "; live discovery edit; approach can unlock again; normal saves can retain it.";
}

std::string ChangeGallery(GallerySection section, GalleryRule rule) {
    ObserveGallery();
    if (const char* reason = ProgressState().Reason()) return std::string("gallery rejected: ") + reason;
    const GallerySnapshot snapshot = ReadGallery();
    if (!(section == GallerySection::Pictures ? snapshot.pictures : snapshot.movies))
        return std::string("gallery rejected: ") + snapshot.reason;
    // Let menu entry/browsing evaluate conditions; eager evaluation exposes hidden movie icons on other screens.
    g_galleryRules.Set(section, rule);
    return std::string(section == GallerySection::Pictures ? "pictures: " : "movies: ") + RuleName(rule) +
           "; gallery-only test override, progression unchanged. Reopen/browse the gallery to refresh.";
}

std::string GalleryReadout() {
    ObserveGallery();
    if (const char* reason = ProgressState().Reason()) return std::string("gallery unavailable: ") + reason;
    const GallerySnapshot snapshot = ReadGallery();
    if (!snapshot.pictures && !snapshot.movies) return std::string("gallery unavailable: ") + snapshot.reason;
    std::string text = "gallery";
    for (GallerySection section : {GallerySection::Pictures, GallerySection::Movies}) {
        text += std::string("\n  ") + (section == GallerySection::Pictures ? "pictures" : "movies") + ": ";
        if (!(section == GallerySection::Pictures ? snapshot.pictures : snapshot.movies)) {
            text += snapshot.reason;
            continue;
        }
        const auto rule = g_galleryRules.Get(section);
        text += RuleName(rule);
        for (size_t i = 0; i < snapshot.bases.size(); ++i) {
            const auto spec = ConditionAt(i);
            if (spec.section != section || (section == GallerySection::Movies && !spec.visibility)) continue;
            const bool natural = NaturalCondition(snapshot.bases[i]) != 0;
            const bool effective = rule == GalleryRule::Natural ? natural : rule == GalleryRule::Unlocked;
            text += " " + std::to_string(section == GallerySection::Pictures ? i + 1 :
                                       (i - kPictureEntries.size()) / 2 + 1) +
                    "[game=" + (natural ? "open" : "locked") + ",effective=" +
                    (effective ? "open" : "locked") + "]";
        }
    }
    return text;
}

void ProgressLog(const std::string& action, const std::string& result) {
    std::ofstream log("devmenu.log", std::ios::app);
    if (!log) {
        RT_LOGF(RT_TAG_RUNTIME, "[devmenu] cannot open devmenu.log for %s\n", action.c_str());
        g_status = result + " (Could not write devmenu.log.)";
        return;
    }
    log << action << " -> " << result << "\n";
    if (!log) RT_LOGF(RT_TAG_RUNTIME, "[devmenu] cannot write devmenu.log for %s\n", action.c_str());
}

const char* PlayerReason(PlayerStats& snapshot, bool* readable = nullptr) {
    if (readable) *readable = false;
    if (const char* reason = ProgressState().Reason()) return reason;
    if (CurrentSceneId() == 0) return "Missing current scene identity.";
    const CpuContext* context = TryGetCpuContext();
    if (!context || context->gpr[13] != kPlayerSda) return "Unsupported game-thread SDA layout.";
    if (!ReadPlayerStats(ProgressRead, snapshot)) return "Unreadable player statistics.";
    if (readable) *readable = true;
    return snapshot.Reason();
}

void ObservePlayerEdits() {
    PlayerStats snapshot;
    const char* reason = PlayerReason(snapshot);
    const uint32_t scene = CurrentScenePtr(), id = CurrentSceneId();
    const bool reset = reason || scene != g_playerEditScene || id != g_playerEditSceneId;
    SnackAreas areas{};
    if (g_snackConfirmation.active &&
        (reset || !ReadSnackAreas(ProgressRead, areas) || !g_snackConfirmation.Matches(scene, id, areas))) {
        g_snackConfirmation.Clear();
        g_status = "Collected-snack confirmation cancelled: scene, availability or area state changed.";
        ProgressLog("snackcancel", g_status);
    }
    if (reset) g_playerInputsReady = false;
    g_playerEditScene = reason ? 0 : scene;
    g_playerEditSceneId = reason ? 0 : id;
}

std::string PlayerReadout() {
    PlayerStats snapshot;
    if (const char* reason = PlayerReason(snapshot)) return std::string("player unavailable: ") + reason;
    return "player health=" + std::to_string(snapshot.health) + "/5 snacks=" + std::to_string(snapshot.snacks) +
           " payment=0; one-time live edits; collected progression is separate.";
}

std::string SnackAreaLabel(uint32_t index, const SnackArea& area) {
    return std::to_string(index) + ". " + CStr(area.title);
}

std::string SnackAreasReadout() {
    PlayerStats player;
    if (const char* reason = PlayerReason(player)) return std::string("snackareas unavailable: ") + reason;
    SnackAreas areas{};
    if (!ReadSnackAreas(ProgressRead, areas)) return "snackareas unavailable: unreadable/modified area schema or counts.";
    std::ostringstream result;
    uint32_t total = 0;
    for (uint32_t i = 1; i < areas.size(); ++i) {
        result << "\n  " << SnackAreaLabel(i, areas[i]) << " collected=" << areas[i].collected
               << " target=" << areas[i].target;
        total += areas[i].collected;
    }
    result << "\nAll real areas collected (sum)=" << total << "; physical pickups/scene-local counts unchanged.";
    return result.str();
}

std::string ChangePlayerStat(PlayerStat stat, uint32_t value) {
    PlayerStats snapshot;
    if (const char* reason = PlayerReason(snapshot)) return std::string("player edit rejected: ") + reason;
    uint32_t before;
    const bool changed = WritePlayerStat(ProgressRead, [&](uint32_t address, uint32_t count) {
        if (stat == PlayerStat::Health && count > snapshot.health) {
            CpuContext call = *TryGetCpuContext();
            CpuContextScope scope(&call);
            call.gpr[3] = count - snapshot.health;
            func_8005A0A8(&call);
            return true;
        }
        return Memory::TryWrite32(address, count);
    }, stat, value, before);
    if (!changed) return "player edit failed: invalid value/state or write/readback failure; inspect live values.";
    return std::string(stat == PlayerStat::Health ? "health " : "spendable snacks ") + std::to_string(before) +
           " -> " + std::to_string(value) + (stat == PlayerStat::Health ?
           "; one-time stat edit, not damage simulation." :
           "; collection totals/pickups unchanged; a normal save can retain it.");
}

std::string StageSnackArea(uint32_t index, uint32_t value) {
    g_snackConfirmation.Clear();
    PlayerStats player;
    if (const char* reason = PlayerReason(player)) return std::string("snackarea rejected: ") + reason;
    SnackAreas areas{};
    if (!ReadSnackAreas(ProgressRead, areas)) return "snackarea rejected: unreadable/modified area schema or counts.";
    if (!g_snackConfirmation.Stage(CurrentScenePtr(), CurrentSceneId(), index, value, areas))
        return "snackarea rejected: select area 1..29 and a count within its live target.";
    g_snackArea = static_cast<int>(index);
    g_snackAreaInput = static_cast<int>(value);
    return "CONFIRM collected progression: " + SnackAreaLabel(index, areas[index]) + " " +
           std::to_string(areas[index].collected) + " -> " + std::to_string(value) +
           ". Can affect galleries and later normal saves; balance/physical pickups unchanged. Use snackconfirm or Cancel.";
}

std::string ConfirmSnackArea() {
    const SnackConfirmation pending = g_snackConfirmation;
    g_snackConfirmation.Clear();
    PlayerStats player;
    if (const char* reason = PlayerReason(player)) return std::string("snackconfirm rejected: ") + reason;
    if (!pending.active) return "snackconfirm rejected: no staged progression edit.";
    if (!WriteSnackArea(ProgressRead, Memory::TryWrite32, pending, CurrentScenePtr(), CurrentSceneId()))
        return "snackconfirm failed: stale confirmation, unsupported state or write/readback failure; inspect counts.";
    return "area " + std::to_string(pending.area) + " collected " + std::to_string(pending.before) + " -> " +
           std::to_string(pending.value) + "; balance/other areas/physical pickups unchanged. Normal saves can retain it.";
}

bool HandlePlayerCommand(const std::string& command, const std::string& arguments) {
    if (!IsPlayerCommand(command)) return false;
    const auto parsed = ParsePlayerCommand(command, arguments);
    using Kind = PlayerCommand::Kind;
    switch (parsed.kind) {
    case Kind::Read: g_status = PlayerReadout(); break;
    case Kind::Health: g_status = ChangePlayerStat(PlayerStat::Health, parsed.value); break;
    case Kind::Snacks: g_status = ChangePlayerStat(PlayerStat::Snacks, parsed.value); break;
    case Kind::Areas: g_status = SnackAreasReadout(); break;
    case Kind::Stage: g_status = StageSnackArea(parsed.area, parsed.value); break;
    case Kind::Confirm: g_status = ConfirmSnackArea(); break;
    case Kind::Cancel: g_snackConfirmation.Clear(); g_status = "Collected-snack confirmation cancelled."; break;
    default:
        g_snackConfirmation.Clear();
        g_status = "Invalid player command. Use player | health 1..5 | snacks 0..99999 | snackareas | "
                   "snackarea INDEX COUNT (stage) | snackconfirm | snackcancel. Pending confirmation cancelled.";
        break;
    }
    return true;
}

bool HandleProgressCommand(const std::string& command, const std::string& arguments) {
    if (command != "warps" && command != "warp" && command != "gallery") return false;
    const auto parsed = ParseProgressCommand(command, arguments);
    switch (parsed.kind) {
    case ProgressCommand::Kind::Warps: g_status = WarpReadout(); break;
    case ProgressCommand::Kind::Warp: g_status = ChangeWarp(parsed.warp, parsed.enabled); break;
    case ProgressCommand::Kind::Gallery: g_status = GalleryReadout(); break;
    case ProgressCommand::Kind::GallerySet: g_status = ChangeGallery(parsed.section, parsed.rule); break;
    default:
        g_status = "Invalid command. Use warps | warp SCENE on|off | gallery [pictures|movies natural|locked|unlocked].";
        break;
    }
    return true;
}

bool SkippableSequence() {
    return SkipControlFor(Read32Or0(kGameMode), Read32Or0(kGameState), CutscenePlaying()) != SkipControl::None;
}

bool SameSkipSequence() {
    return SkippableSequence() && Read32Or0(kGameMode) == g_skipMode &&
           Read32Or0(kGameState) == g_skipState && Read32Or0(kCutsceneMgr) == g_skipManager;
}

// Presses the game's own skip button (A in a recorded cutscene, Start on the title intro / attract demo) until the
// game takes it or the sequence ends.
void RequestSkip() {
    if (!SkippableSequence()) {
        g_status = "No recorded cutscene or title/demo sequence is playing.";
        return;
    }
    g_skipRequest.Begin(SDL_GetTicks());
    g_skipMode = Read32Or0(kGameMode);
    g_skipState = Read32Or0(kGameState);
    g_skipManager = Read32Or0(kCutsceneMgr);
    g_skipButtons = SkipControlFor(g_skipMode, g_skipState, g_skipManager != 0) == SkipControl::Start
                        ? PAD_BUTTON_START : PAD_BUTTON_A;
    g_status = "Requesting the game's normal skip; waiting for the skippable interval.";
}

bool ReadPlayer(Spot& s) {
    const uint32_t mat = Read32Or0(kPlayerFramePtr);
    if (!IsGuestPtr(mat)) return false;
    s.x = ReadF(mat + 0x30);
    s.y = ReadF(mat + 0x34);
    s.z = ReadF(mat + 0x38);
    s.yaw = std::atan2(ReadF(mat + 0x20), ReadF(mat + 0x28));
    s.scene = CurrentSceneId();
    return true;
}

void WriteYawMatrix(uint32_t m, float yaw) {
    const float c = std::cos(yaw), s = std::sin(yaw);
    const float rows[3][3] = {{c, 0, -s}, {0, 1, 0}, {s, 0, c}};  // right, up, at
    for (uint32_t r = 0; r < 3; ++r)
        for (uint32_t k = 0; k < 3; ++k) WriteF(m + r * 0x10 + k * 4, rows[r][k]);
}

// Player entity frame ([globals+0x238]): +0x00 matrix (pos +0x30), +0x80 previous position, two Y-axis rotations
// (axis +0x98 / angle +0xA4, axis +0xB8 / angle +0xC4) the matrix is rebuilt from. The model instance matrix
// ([[globals+0x224]+0x20]) is what the scene setup also moves at spawn.
bool TeleportInScene(const Spot& s) {
    const uint32_t frame = Read32Or0(kPlayerFramePtr);
    const uint32_t holder = Read32Or0(kPlayerModelPtr);
    const uint32_t model = IsGuestPtr(holder) ? Read32Or0(holder + 0x20) : 0;
    if (!IsGuestPtr(frame) || !IsGuestPtr(model)) return false;
    for (const uint32_t m : {frame, model}) {
        WriteYawMatrix(m, s.yaw);
        WriteF(m + 0x30, s.x);
        WriteF(m + 0x34, s.y);
        WriteF(m + 0x38, s.z);
    }
    WriteF(frame + 0x80, s.x);
    WriteF(frame + 0x84, s.y);
    WriteF(frame + 0x88, s.z);
    WriteF(frame + 0xA4, s.yaw);
    WriteF(frame + 0xC4, s.yaw);
    for (const uint32_t v : {kCameraTarget, kCameraTarget + 0xCu}) {
        WriteF(v, s.x);
        WriteF(v + 4, s.y);
        WriteF(v + 8, s.z);
    }
    return true;
}

bool SwitchScene(uint32_t id, float yawRadians) {
    const uint32_t scene = CurrentScenePtr();
    if (!scene || !InPlay() || Read32Or0(scene + 0x70)) return false;
    for (uint32_t a = kFakePortal; a < kFakePortalAsset + 0x40u; a += 4) Memory::Write32(a, 0);
    Memory::Write32(kFakePortal + 0x10, kFakePortalAsset);
    Memory::Write32(kFakePortalAsset + 0x08, 0);  // camera: none -> the scene's default
    Memory::Write32(kFakePortalAsset + 0x0C, 0);  // spawn marker: none -> the player asset's position
    WriteF(kFakePortalAsset + 0x10, yawRadians * 180.0f / 3.14159265f);
    Memory::Write32(kFakePortalAsset + 0x14, id);
    Memory::Write32(scene + 0x70, kFakePortal);
    return true;
}

// Free camera: RwCameraBeginUpdate (0x80168C78, override at the end of this file) gets the main camera's frame
// replaced by this pose; RenderWare then rebuilds the view matrix and the culling frustum from it. The main camera is
// [globals + 0] (RwCamera: +4 frame, +0x18 beginUpdate); the frame holds the modelling matrix at +0x10 and the world
// matrix (LTM) at +0x50, rows right / up / at / pos 16 bytes apart, right = up x at. Game input is held while it is on.
constexpr uint32_t kMainCameraPtr = 0x80245190u;
struct FreeCam {
    bool on = false;
    float x = 0, y = 0, z = 0, yaw = 0, pitch = 0;  // yaw 0 looks along +z, pitch > 0 looks down
};
FreeCam g_cam;
// "camspin DEG" / "cammove DX DY DZ": the free camera turns or moves this much every frame (steady motion for
// scripted tests: frame-to-frame comparisons, motion, temporal effects). Zero stops.
float g_camSpinDegrees = 0.0f;
float g_camMove[3] = {0.0f, 0.0f, 0.0f};
uint32_t g_camScene = 0, g_camSceneId = 0;  // the scene the free camera belongs to

void CamRows(const FreeCam& c, float rows[4][3]) {
    const float cp = std::cos(c.pitch), sp = std::sin(c.pitch), cy = std::cos(c.yaw), sy = std::sin(c.yaw);
    const float at[3] = {sy * cp, -sp, cy * cp};
    const float right[3] = {cy, 0.0f, -sy};  // world up x at, normalised (on screen this points left)
    const float up[3] = {at[1] * right[2] - at[2] * right[1], at[2] * right[0] - at[0] * right[2],
                         at[0] * right[1] - at[1] * right[0]};  // at x right
    for (int k = 0; k < 3; ++k) {
        rows[0][k] = right[k];
        rows[1][k] = up[k];
        rows[2][k] = at[k];
    }
    rows[3][0] = c.x;
    rows[3][1] = c.y;
    rows[3][2] = c.z;
}

uint32_t MainCameraFrame() {
    const uint32_t camera = Read32Or0(kMainCameraPtr);
    const uint32_t frame = IsGuestPtr(camera) ? Read32Or0(camera + 4) : 0;
    return IsGuestPtr(frame) ? frame : 0;
}

// Start the free camera where the game camera is. Read the modelling matrix (what the game camera writes), not the
// LTM: right after the hub intro ends on its own the LTM is identity for a few seconds (free camera at the origin).
bool ReadMainCamera(FreeCam& c) {
    const uint32_t frame = MainCameraFrame();
    if (!frame) return false;
    const float ax = ReadF(frame + 0x30), ay = ReadF(frame + 0x34), az = ReadF(frame + 0x38);
    c.x = ReadF(frame + 0x40);
    c.y = ReadF(frame + 0x44);
    c.z = ReadF(frame + 0x48);
    c.yaw = std::atan2(ax, az);
    c.pitch = std::asin(std::clamp(-ay, -1.0f, 1.0f));
    return true;
}

// Spin and move values end with the free camera: a later "freecam on" must not start moving by itself.
void ClearCamMotion() {
    g_camSpinDegrees = 0.0f;
    g_camMove[0] = g_camMove[1] = g_camMove[2] = 0.0f;
}

void SetFreecam(bool on) {
    if (!on) ClearCamMotion();
    if (on && !g_cam.on && !ReadMainCamera(g_cam)) {
        g_status = "Camera not found.";
        return;
    }
    g_cam.on = on;
    if (on) {
        g_camScene = CurrentScenePtr();
        g_camSceneId = CurrentSceneId();
    }
    g_status = on ? "Free camera on" : "Free camera off";
}

// Spots saved with the free camera on keep its pose.
void AddCam(Spot& s) {
    s.cam = g_cam.on;
    if (s.cam) {
        s.cx = g_cam.x;
        s.cy = g_cam.y;
        s.cz = g_cam.z;
        s.cyaw = g_cam.yaw;
        s.cpitch = g_cam.pitch;
    }
}

void ApplySpotCam(const Spot& s) {
    if (!s.cam) return;
    g_cam = {true, s.cx, s.cy, s.cz, s.cyaw, s.cpitch};
    g_camScene = CurrentScenePtr();
    g_camSceneId = CurrentSceneId();
}

// Pad: left stick move, right stick look, LT/RT down/up, hold A fast / B slow. Keyboard: WASD, Q/E down/up, arrows
// look, Shift fast, Ctrl slow. Not while the menu has focus (its own navigation uses them).
void UpdateFreecam(bool menuFocused) {
    static SDL_Gamepad* pad = nullptr;
    if (!g_cam.on) return;
    // Once per frame (the camera itself is updated several times per frame).
    if (g_camSpinDegrees != 0.0f) g_cam.yaw += g_camSpinDegrees * 3.14159265f / 180.0f;
    g_cam.x += g_camMove[0];
    g_cam.y += g_camMove[1];
    g_cam.z += g_camMove[2];
    if (pad && !SDL_GamepadConnected(pad)) {
        SDL_CloseGamepad(pad);
        pad = nullptr;
    }
    if (!pad) {
        int n = 0;
        if (SDL_JoystickID* ids = SDL_GetGamepads(&n)) {
            if (n > 0) pad = SDL_OpenGamepad(ids[0]);
            SDL_free(ids);
        }
    }
    if (menuFocused) return;
    const float dt = std::clamp(ImGui::GetIO().DeltaTime, 0.0f, 0.1f);
    auto axis = [&](SDL_GamepadAxis a) {
        if (!pad) return 0.0f;
        const float v = SDL_GetGamepadAxis(pad, a) / 32767.0f;
        return std::fabs(v) < 0.2f ? 0.0f : v;
    };
    auto button = [&](SDL_GamepadButton b) { return pad && SDL_GetGamepadButton(pad, b); };
    const bool* keys = SDL_GetKeyboardState(nullptr);
    auto key = [&](SDL_Scancode k) { return keys && keys[k] ? 1.0f : 0.0f; };
    float fwd = -axis(SDL_GAMEPAD_AXIS_LEFTY) + key(SDL_SCANCODE_W) - key(SDL_SCANCODE_S);
    float side = axis(SDL_GAMEPAD_AXIS_LEFTX) + key(SDL_SCANCODE_D) - key(SDL_SCANCODE_A);
    float lift = axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) - axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER) + key(SDL_SCANCODE_E) -
                 key(SDL_SCANCODE_Q);
    // RenderWare's "right" row points to the screen's left (and yaw grows to the left): both are negated below
    const float turn = axis(SDL_GAMEPAD_AXIS_RIGHTX) + key(SDL_SCANCODE_RIGHT) - key(SDL_SCANCODE_LEFT);
    const float tilt = axis(SDL_GAMEPAD_AXIS_RIGHTY) + key(SDL_SCANCODE_DOWN) - key(SDL_SCANCODE_UP);
    float speed = 8.0f;  // units per second (Scooby runs ~6)
    if (button(SDL_GAMEPAD_BUTTON_SOUTH) || key(SDL_SCANCODE_LSHIFT)) speed *= 4.0f;
    if (button(SDL_GAMEPAD_BUTTON_EAST) || key(SDL_SCANCODE_LCTRL)) speed *= 0.2f;
    g_cam.yaw -= turn * 2.0f * dt;
    g_cam.pitch = std::clamp(g_cam.pitch + tilt * 1.5f * dt, -1.55f, 1.55f);
    // level moves: forward/back follow only the yaw (pitch doesn't climb or dive), height only from LT/RT
    const float sy = std::sin(g_cam.yaw), cy = std::cos(g_cam.yaw);
    g_cam.x += (sy * fwd - cy * side) * speed * dt;
    g_cam.y += lift * speed * dt;
    g_cam.z += (cy * fwd + sy * side) * speed * dt;
}

void GoToSpot(const Spot& s) {
    if (g_sceneRequest.Active() || g_pendingSpot) {
        g_status = "A level/spot transfer is already pending. Wait for it or cancel it first.";
        return;
    }
    if (!InPlay() || CutscenePlaying() || !Read32Or0(kPlayerControl)) {
        g_status = "Close the pause menu and skip or finish the cutscene before teleporting to a spot.";
        return;
    }
    if (s.scene == CurrentSceneId()) {
        g_status = TeleportInScene(s) ? "Teleported to " + s.name : "Player not found.";
        ApplySpotCam(s);
        return;
    }
    LoadLevels();
    if (!IsPlayable(s.scene) || !g_sceneRequest.Begin(s.scene, SDL_GetTicks())) {
        g_status = "The spot's destination is not a playable level.";
        return;
    }
    g_pending = s;
    g_pendingSpot = true;
    g_pendingSettle = g_pendingAge = 0;
    g_status = "Loading " + Lower(IdString(s.scene)) + ", then teleporting to " + s.name;
}

void GoToScene(uint32_t id) {
    LoadLevels();
    if (g_sceneRequest.Active() || g_pendingSpot) {
        g_status = "A level/spot transfer is already pending. Wait for it or cancel it first.";
        return;
    }
    if (!IsPlayable(id)) {
        g_status = "Unknown level ID.";
        return;
    }
    if (!IsPlayable(CurrentSceneId())) {
        g_status = "Start or load a game first. Debug travel cannot initialize a game from the title/demo screen.";
        return;
    }
    if (id == CurrentSceneId()) {
        g_status = "Already in " + Lower(IdString(id)) + ".";
        return;
    }
    g_pending = {};
    g_pending.scene = id;
    g_sceneRequest.Begin(id, SDL_GetTicks());
    g_status = "Queued " + Lower(IdString(id)) + ". Close the pause menu or skip/finish the cutscene to travel.";
}

void UpdatePending() {
    if (g_sceneRequest.Active()) {
        const uint32_t scene = CurrentScenePtr();
        const auto action = g_sceneRequest.Update(CurrentSceneId(), InPlay(),
                                                 CutscenePlaying() || !Read32Or0(kPlayerControl),
                                                 scene && Read32Or0(scene + 0x70), SDL_GetTicks());
        if (action == SceneRequest::Action::Submit) {
            SetFreecam(false);
            if (!SwitchScene(g_pending.scene, g_pending.yaw)) {
                g_sceneRequest.Cancel();
                g_pendingSpot = false;
                g_status = "Level switch refused: the game is not ready or another portal is pending.";
            } else {
                g_status = "Loading " + Lower(IdString(g_pending.scene)) + "...";
            }
        } else if (action == SceneRequest::Action::Timeout) {
            g_pendingSpot = false;
            g_status = "Level travel timed out. Close the pause menu or finish the cutscene, then retry.";
        } else if (action == SceneRequest::Action::Arrived) {
            g_status = "Loaded " + Lower(IdString(g_pending.scene)) + ".";
            g_pendingAge = g_pendingSettle = 0;
        }
        if (g_sceneRequest.Active()) return;
    }
    if (!g_pendingSpot) return;
    if (++g_pendingAge > kPendingTimeoutFrames) {
        g_pendingSpot = false;
        g_status = "Gave up waiting for " + Lower(IdString(g_pending.scene)) + ".";
        return;
    }
    if (!InPlay() || CutscenePlaying() || !Read32Or0(kPlayerControl) || CurrentSceneId() != g_pending.scene) {
        g_pendingSettle = 0;
        return;
    }
    if (++g_pendingSettle < kSettleFrames) return;
    g_pendingSpot = false;
    g_status = TeleportInScene(g_pending) ? "Teleported to " + g_pending.name : "Player not found.";
    ApplySpotCam(g_pending);
}

// Scooby's geometry flag and material colour words.
std::vector<std::pair<uint32_t, bool>> PlayerTintWords() {  // address, is the geometry flags word
    std::vector<std::pair<uint32_t, bool>> words;
    for (uint32_t inst = Read32Or0(kPlayerModelPtr), n = 0; IsGuestPtr(inst) && n < 32; inst = Read32Or0(inst), ++n) {
        const uint32_t atomic = Read32Or0(inst + 0x10);
        const uint32_t geom = IsGuestPtr(atomic) ? Read32Or0(atomic + 0x18) : 0;
        if (!IsGuestPtr(geom)) continue;
        words.push_back({geom + 8, true});
        const uint32_t mats = Read32Or0(geom + 0x20), count = Read32Or0(geom + 0x24);
        for (uint32_t m = 0; IsGuestPtr(mats) && m < count && m < 64; ++m)
            if (const uint32_t mat = Read32Or0(mats + m * 4); IsGuestPtr(mat)) words.push_back({mat + 4, false});
    }
    return words;
}

void ApplyTint() {
    for (const auto& [addr, isFlags] : PlayerTintWords()) {
        const uint32_t v = Read32Or0(addr), want = isFlags ? v | 0x40u : kGodTint;
        if (v == want) continue;
        g_tintSaved.emplace(addr, v);
        Memory::Write32(addr, want);
    }
}

// Only words that still belong to Scooby's model: a scene load may have freed the ones tinted before.
void RestoreTint() {
    for (const auto& [addr, isFlags] : PlayerTintWords())
        if (const auto it = g_tintSaved.find(addr); it != g_tintSaved.end()) Memory::Write32(addr, it->second);
    g_tintSaved.clear();
}

void SetGod(bool on) {
    if (on == g_god) return;
    g_god = on;
    if (on) {
        g_takeDamageSaved = Read32Or0(kTakeDamage);
        Memory::Write32(kTakeDamage, 0);
        if (InPlay()) ApplyTint();
    } else {
        Memory::Write32(kTakeDamage, g_takeDamageSaved);
        if (InPlay()) RestoreTint();
        g_tintSaved.clear();
    }
}

// Every frame: sd2.ini may be read again on a load, and a new scene can bring a new player model.
void UpdateGod() {
    if (!g_god) return;
    if (Read32Or0(kTakeDamage)) Memory::Write32(kTakeDamage, 0);
    if (InPlay()) ApplyTint();
}

// Power-ups: one bit each in globals + 0x5B8 (the bit index is the pickup's byte +5; 0x8004F0FC ORs it in, the
// pause-menu cheat in 0x800ABF08 sets all 15). A new game copies sd2.ini's eSPECIAL_* mask (globals + 0x820, read in
// 0x800BE6B8 in this bit order) into it (0x80057748); a scene change keeps it (tested i004 -> i001). Save data: the
// 'PLYR' block reader 0x800CF2B8 reads it back.
constexpr uint32_t kPowerups = 0x80245748u;  // globals + 0x5B8
// GIHE78 rev 1: mnu4.HIP's MAP COLLECTED COND hashes "Map Item Recieved" to 0x8F103F86. The variable table
// at 0x801D7800 resolves it to 0x800D5990, which reads r13-0x72A8. The normal grant helper (0x800D73F8,
// dispatcher event 0x101) only writes 1 here; reset 0x800D7840 writes 0. Mirror those exact writes to toggle,
// without changing Shovel, warp gates, room discovery or any other gadget. 0x800D7720/778C load/save it.
constexpr uint32_t kMapReceived = 0x80270FD8u;

uint32_t Powerups() { return Read32Or0(kPowerups); }
// Only the 15 power-up bits change; any other bit in the word is left alone.
void SetPowerups(uint32_t mask, uint32_t bits) {
    Memory::Write32(kPowerups, WithPowerupBits(Powerups(), mask, bits));
}

uint32_t PowerupAddress(const Powerup& power) { return power.bit ? kPowerups : kMapReceived; }

bool HasPowerup(const Powerup& power) {
    return PowerupEnabled(power, Read32Or0(PowerupAddress(power)));
}

void SetPowerup(const Powerup& power, bool on) {
    const uint32_t address = PowerupAddress(power);
    Memory::Write32(address, WithPowerup(power, Read32Or0(address), on));
}

void SetAllPowerups(bool on) {
    // Unlock the main-game set without granting the unused gadgets. Lock all still clears every gadget.
    SetPowerups(on ? kMainGamePowerups : kAllPowerups, on ? kMainGamePowerups : 0);
    Memory::Write32(kMapReceived, on ? 1u : 0u);
}

std::string PowerupList() {
    const uint32_t v = Powerups();
    char b[32];
    std::snprintf(b, sizeof b, "powerups %04X:", v);
    std::string s = b;
    for (const auto& power : kPowerupList)
        if (HasPowerup(power)) s += std::string(" ") + power.key;
    return s;
}

uint32_t BE32(const std::vector<uint8_t>& d, size_t o) {
    return o + 4 <= d.size() ? (uint32_t{d[o]} << 24) | (uint32_t{d[o + 1]} << 16) | (uint32_t{d[o + 2]} << 8) | d[o + 3] : 0;
}

// HIP: HIPA (no size), PACK, DICT > ATOC > AHDR (id, type, offset, size, plus, flags, ADBG: size +4, name +12).
void WalkHip(const std::vector<uint8_t>& d, size_t off, size_t end, int depth) {
    while (off + 8 <= end && depth < 4) {
        const uint32_t tag = BE32(d, off), size = BE32(d, off + 4);
        const size_t body = off + 8;
        if (tag == IdFromString("HIPA")) {
            off = body;
            continue;
        }
        if (tag == IdFromString("DICT") || tag == IdFromString("ATOC")) {
            WalkHip(d, body, std::min(end, body + size), depth + 1);
        } else if (tag == IdFromString("AHDR") && BE32(d, body + 4) == IdFromString("NPC ") &&
                   BE32(d, body + 24) == IdFromString("ADBG")) {
            const size_t nameEnd = std::min(end, body + 32 + BE32(d, body + 28));
            std::string name;
            for (size_t i = body + 36; i < nameEnd && d[i]; ++i) name.push_back(static_cast<char>(d[i]));
            while (!name.empty() && name.back() == ' ') name.pop_back();
            g_npcNames[BE32(d, body)] = name;
        }
        off = body + size;
    }
}

void LoadNpcNames(uint32_t sceneId) {
    if (sceneId == g_namesSceneId) return;
    g_namesSceneId = sceneId;
    g_npcNames.clear();
    const std::filesystem::path root = RuntimeConfigFile::ResolvedDvdRoot();
    if (root.empty()) return;
    const std::string id = Lower(IdString(sceneId));
    std::ifstream in(root / "files" / (std::string(1, static_cast<char>(std::toupper(id[0]))) + "0") / (id + ".HIP"),
                     std::ios::binary);
    const std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    WalkHip(data, 0, data.size(), 0);
}

// A new scene (or the same one rebuilt) starts with every monster on.
void RefreshMonsters() {
    const uint32_t scene = CurrentScenePtr(), id = CurrentSceneId();
    const uint32_t list = Read32Or0(scene + 0x78), count = Read32Or0(scene + 0x74);
    if (id == g_monSceneId && list == g_monList && count == g_monCount) return;
    g_monSceneId = id;
    g_monList = list;
    g_monCount = count;
    g_monsters.clear();
    LoadNpcNames(id);
    for (uint32_t i = 0; IsGuestPtr(list) && i < count && i < 8000; ++i) {
        const uint32_t base = Read32Or0(list + i * 4);
        if (!IsGuestPtr(base) || Memory::Read8(base + 4) != kNpcBaseType) continue;
        Monster m;
        m.base = base;
        const uint32_t asset = Read32Or0(base + 0x10);
        m.asset = IsGuestPtr(asset) ? Read32Or0(asset) : Read32Or0(base);
        const auto it = g_npcNames.find(m.asset);
        char hex[16];
        std::snprintf(hex, sizeof hex, "%08X", m.asset);
        m.name = it != g_npcNames.end() && !it->second.empty() ? it->second : hex;
        g_monsters.push_back(std::move(m));
    }
}

// Every position the entity has: frame, previous frame position, model instance matrices, bound centre.
std::vector<uint32_t> MonsterPosAddrs(uint32_t base) {
    std::vector<uint32_t> addrs;
    if (const uint32_t frame = Read32Or0(base + 0x40); IsGuestPtr(frame)) {
        addrs.push_back(frame + 0x30);
        addrs.push_back(frame + 0x80);
    }
    for (uint32_t inst = Read32Or0(base + 0x2C), n = 0; IsGuestPtr(inst) && n < 32; inst = Read32Or0(inst), ++n)
        if (const uint32_t mat = Read32Or0(inst + 0x20); IsGuestPtr(mat)) addrs.push_back(mat + 0x30);
    addrs.push_back(base + 0x4C);
    return addrs;
}

// Off: no update, parked at (2000 + 50i, -500, 2000). Repeated every frame in case the game sets them again.
void ParkMonster(Monster& m, size_t index) {
    if (const uint32_t update = Read32Or0(m.base + 0x30)) {
        m.update = update;
        Memory::Write32(m.base + 0x30, 0);
    }
    const float park[3] = {2000.0f + 50.0f * static_cast<float>(index), -500.0f, 2000.0f};
    for (const uint32_t a : MonsterPosAddrs(m.base)) {
        for (uint32_t k = 0; k < 3; ++k) {
            const uint32_t w = a + 4 * k;
            if (std::none_of(m.saved.begin(), m.saved.end(), [w](const auto& s) { return s.first == w; }))
                m.saved.push_back({w, Read32Or0(w)});
            WriteF(w, park[k]);
        }
    }
    m.off = true;
}

void RestoreMonster(Monster& m) {
    if (!m.off) return;
    if (m.update && !Read32Or0(m.base + 0x30)) Memory::Write32(m.base + 0x30, m.update);
    for (const auto& [addr, value] : m.saved) Memory::Write32(addr, value);
    m.saved.clear();
    m.off = false;
}

void SetAllMonstersOff(bool off) {
    g_allMonstersOff = off;
    if (!off)
        for (Monster& m : g_monsters) RestoreMonster(m);
}

void UpdateMonsters() {
    if (!InPlay()) return;
    RefreshMonsters();
    for (size_t i = 0; i < g_monsters.size(); ++i)
        if (g_allMonstersOff || g_monsters[i].off) ParkMonster(g_monsters[i], i);
}

Monster* FindMonster(const std::string& key) {
    for (size_t i = 0; i < g_monsters.size(); ++i)
        if (std::to_string(i) == key || Lower(g_monsters[i].name) == Lower(key)) return &g_monsters[i];
    return nullptr;
}

std::string MonsterList() {
    std::string out = std::to_string(g_monsters.size()) + " monsters" + (g_allMonstersOff ? " (all off)" : "");
    for (size_t i = 0; i < g_monsters.size(); ++i) {
        const Monster& m = g_monsters[i];
        const uint32_t frame = Read32Or0(m.base + 0x40);
        char b[200];
        std::snprintf(b, sizeof b, "\n  %zu %-10s %08X base %08X %s update %08X pos %.2f %.2f %.2f bound %.2f %.2f %.2f", i,
                      m.name.c_str(), m.asset, m.base, m.off ? "OFF" : "on ", Read32Or0(m.base + 0x30),
                      IsGuestPtr(frame) ? ReadF(frame + 0x30) : 0.f, IsGuestPtr(frame) ? ReadF(frame + 0x34) : 0.f,
                      IsGuestPtr(frame) ? ReadF(frame + 0x38) : 0.f, ReadF(m.base + 0x4C), ReadF(m.base + 0x50),
                      ReadF(m.base + 0x54));
        out += b;
    }
    return out;
}

// Textures tab: every texture drawn in this level, from aurora's list (aurora_texture_drawn). The menu clears it on
// entering a level; aurora then drops its texture caches, so everything on screen is noted again.
std::vector<AuroraDrawnTexture> g_levelTextures;  // sorted by name
uint32_t g_levelTexturesGeneration = UINT32_MAX;
uint32_t g_drawnScene = 0;
std::string g_findName;  // texture drawn solid magenta ("Find"), empty = none

void RefreshLevelTextures() {
    const uint32_t generation = aurora_texture_drawn_generation();
    if (generation == g_levelTexturesGeneration) return;
    g_levelTexturesGeneration = generation;
    g_levelTextures.resize(aurora_texture_drawn(nullptr, 0));
    const size_t n = aurora_texture_drawn(g_levelTextures.data(), g_levelTextures.size());
    g_levelTextures.resize(std::min(n, g_levelTextures.size()));
    std::sort(g_levelTextures.begin(), g_levelTextures.end(),
              [](const AuroraDrawnTexture& a, const AuroraDrawnTexture& b) { return std::strcmp(a.name, b.name) < 0; });
}

// Draws that texture solid magenta wherever it is used (any texture, with HD textures on or off); "" = off.
void SetFind(const std::string& name) {
    g_findName = name;
    aurora_texture_replacement_highlight(name.c_str());
    g_status = name.empty() ? "Find off" : "Finding " + name + " (magenta)";
}

void UpdateDrawn() {
    static bool tracking = false;
    if (!tracking) {
        aurora_texture_track_drawn(true);
        tracking = true;
    }
    if (!InPlay()) return;
    const uint32_t scene = CurrentSceneId();
    if (scene != g_drawnScene) {  // new level: forget the last one's textures
        g_drawnScene = scene;
        aurora_texture_replacement_reset_used();
    }
}

// Spots are per scene: a name can be saved once in each scene. This scene's spot with that name, else the first one.
const Spot* FindSpot(const std::string& name, uint32_t scene) {
    const Spot* any = nullptr;
    for (const Spot& s : g_spots) {
        if (s.name != name) continue;
        if (s.scene == scene) return &s;
        if (!any) any = &s;
    }
    return any;
}

// devmenu.txt (cwd = Play), read every 30 frames and then deleted; results go to devmenu.log. The file waits (is
// left alone) until the game is in play with no scene/spot transfer pending, unless every line is "skip" or, with no
// transfer pending, "scene".
std::string ReadinessText() {
    ObserveGallery();
    const ProgressAvailability state = ProgressState();
    const auto flag = [](uint32_t address) -> std::string {
        uint32_t value;
        if (!ProgressRead(address, value)) return "unavailable";
        return value ? "yes" : "no";
    };
    const bool layout = no100f_game_state::g_diagnosticLayoutVerified.load();
    const auto guestFlag = [&](uint32_t address) { return layout ? flag(address) : "unsupported"; };
    const auto guestWord = [&](uint32_t address) -> std::string {
        uint32_t value;
        if (!layout) return "unsupported";
        return ProgressRead(address, value) ? std::to_string(value) : "unavailable";
    };
    PlayerStats player;
    const char* playerReason = PlayerReason(player);
    return std::string("interaction readiness: ") + (state.Reason() ? state.Reason() : "ready") +
           "\n  mode=" + guestWord(kGameMode) + " state=" + guestWord(kGameState) +
           "\n  cutscene=" + guestFlag(kCutsceneMgr) + " movie=" + guestFlag(no100f_game_state::kMovieAddress) +
           " control=" + guestFlag(kPlayerControl) +
           "\n  portal=" + (CurrentScenePtr() ? guestFlag(CurrentScenePtr() + 0x70) : "unavailable") +
           " travel=" + (g_sceneRequest.Active() ? "pending" : "none") +
           " spot=" + (g_pendingSpot ? "pending" : "none") +
           " freecam=" + (g_cam.on ? "on" : "off") + " input_capture=" + (BlocksInput() ? "yes" : "no") +
           "\n  pictures=" + RuleName(g_galleryRules.Get(GallerySection::Pictures)) +
           " movies=" + RuleName(g_galleryRules.Get(GallerySection::Movies)) +
           "\n  player_edits=" + (playerReason ? playerReason : "ready");
}

std::string ProgressReceipt() {
    std::ostringstream result;
    result << "progress receipt build=" << BuildInfo::Id() << "\n" << WhereText();
    result << "\nprofile_data=" << RuntimeConfigFile::PathToUtf8(RuntimeConfigFile::ApplicationDataDirectory())
           << "\nprofile_saves=" << RuntimeConfigFile::PathToUtf8(RuntimeConfigFile::SavesDirectory());
    if (no100f_game_state::g_diagnosticLayoutVerified.load()) {
        uint32_t map, powers;
        if (ProgressRead(kMapReceived, map) && ProgressRead(kPowerups, powers))
            result << "\nMap=" << map << " gadgets=0x" << std::hex << powers << std::dec;
        else
            result << "\nMap/gadgets unavailable: unreadable state";
    } else {
        result << "\nMap/gadgets unavailable: unsupported layout";
    }
    result << "\n" << PlayerReadout() << "\n" << WarpReadout() << "\n" << GalleryReadout() << "\n" << ReadinessText();
    return result.str();
}

void DrawWarps() {
    ImGui::TextWrapped("One-time live discovery edits. Approaching a gate can unlock it again. Normal saves can retain changes.");
    if (!no100f_game_state::g_diagnosticLayoutVerified.load()) {
        ImGui::TextDisabled("Unavailable: unsupported executable layout.");
        return;
    }
    std::array<uint32_t, 26> flags{};
    if (!ReadWarps(ProgressRead, flags)) {
        ImGui::TextWrapped("Unavailable: unreadable/modified table or non-boolean flag.");
        return;
    }
    const char* reason = ProgressState().Reason();
    if (reason) ImGui::TextWrapped("Edits unavailable: %s", reason);
    uint32_t discovered = 0;
    for (uint32_t flag : flags) discovered += flag;
    ImGui::Text("Discovered %u / 26", discovered);
    for (size_t i = 0; i < flags.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        ImGui::TextWrapped("%s%s", SceneName(kWarpScenes[i]).c_str(),
                           CurrentSceneId() == kWarpScenes[i] ? " (current scene)" : "");
        ImGui::Text("Index %zu: discovery %u", i, flags[i]);
        ImGui::SameLine();
        ImGui::BeginDisabled(reason != nullptr);
        if (ImGui::Button(flags[i] ? "Disable" : "Enable")) {
            g_status = ChangeWarp(i, flags[i] == 0);
            ProgressLog("warp " + Lower(IdString(kWarpScenes[i])), g_status);
        }
        ImGui::EndDisabled();
        ImGui::PopID();
        ImGui::Separator();
    }
}

void DrawGallery() {
    ImGui::TextWrapped("H003-only access tests, not progression edits. Overrides clear when leaving the gallery. Normal movie playback can still update watched state.");
    const GallerySnapshot snapshot = ReadGallery();
    if (snapshot.reason) ImGui::TextWrapped("%s", snapshot.reason);
    const char* reason = ProgressState().Reason();
    if (reason) ImGui::TextWrapped("Edits unavailable: %s", reason);
    for (GallerySection section : {GallerySection::Pictures, GallerySection::Movies}) {
        const bool available = section == GallerySection::Pictures ? snapshot.pictures : snapshot.movies;
        const char* label = section == GallerySection::Pictures ? "Picture Gallery" : "Movie Gallery";
        ImGui::PushID(label);
        ImGui::Text("%s: %s", label, RuleName(g_galleryRules.Get(section)));
        int selected = static_cast<int>(g_galleryRules.Get(section));
        ImGui::BeginDisabled(!available || reason != nullptr);
        if (ImGui::Combo("Test access", &selected, "Game rules\0Force locked\0Force unlocked\0")) {
            g_status = ChangeGallery(section, static_cast<GalleryRule>(selected));
            ProgressLog(std::string("gallery ") + label, g_status);
        }
        ImGui::EndDisabled();
        if (available && !reason && ImGui::TreeNode("Natural availability (read-only)")) {
            if (section == GallerySection::Pictures) {
                CpuContext call = *TryGetCpuContext();
                CpuContextScope scope(&call);
                func_800D5150(&call);
                ImGui::Text("Snack-complete areas: %u / 30", static_cast<uint32_t>(call.gpr[3]));
            }
            for (size_t i = 0; i < snapshot.bases.size(); ++i) {
                const auto spec = ConditionAt(i);
                if (spec.section != section || (section == GallerySection::Movies && !spec.visibility)) continue;
                const unsigned number = static_cast<unsigned>(section == GallerySection::Pictures ? i + 1 :
                                                              (i - kPictureEntries.size()) / 2 + 1);
                const bool natural = NaturalCondition(snapshot.bases[i]) != 0;
                const GalleryRule rule = g_galleryRules.Get(section);
                const bool effective = rule == GalleryRule::Natural ? natural : rule == GalleryRule::Unlocked;
                ImGui::Text("%s %u: game %s, effective %s", section == GallerySection::Pictures ? "Picture" : "Movie",
                            number, natural ? "open" : "locked", effective ? "open" : "locked");
                if (section == GallerySection::Pictures) {
                    ImGui::SameLine();
                    ImGui::TextDisabled("(requires %u complete areas)", spec.threshold);
                }
            }
            ImGui::TreePop();
        }
        ImGui::PopID();
    }
    ImGui::BeginDisabled(reason != nullptr || (!snapshot.pictures && !snapshot.movies));
    if (ImGui::Button("Clear gallery overrides")) {
        g_galleryRules.Clear();
        g_status = "Gallery overrides cleared. Reopen/browse the gallery to refresh.";
        ProgressLog("gallery clear", g_status);
    }
    ImGui::EndDisabled();
    ImGui::TextWrapped("Visibility refreshes through normal gallery entry/browsing. Close/reopen the gallery after changes.");
}

void DrawDiagnostics() {
    ImGui::TextWrapped("%s", ReadinessText().c_str());
    if (ImGui::Button("Log progression receipt")) {
        g_status = ProgressReceipt();
        ProgressLog("receipt", g_status);
    }
    ImGui::TextDisabled("Read-only; local devmenu.log only. No import/restore.");
}

//   scene ID            go to scene ID (start position; queued until the game is in play with no cutscene)
//   skip                skip the recorded cutscene / title intro / attract demo with the game's own button
//   spot NAME           go to a saved spot
//   save NAME           save the current spot
//   tp X Y Z [YAWDEG]   teleport in this scene
//   where               log the scene and Scooby's position
//   peek ADDR [N]       log N (default 64) words from ADDR
//   frame               peek the player frame
//   god on|off          god mode
//   powerups [all|none|HEX]  log powers; unlock main-game set / lock everything / set gadget mask (Map unchanged)
//   powerup NAME on|off unlock / lock one (Map or sd2.ini name without eSPECIAL_, e.g. Spring)
//   player / health 1..5 / snacks 0..99999  read / one-time player-stat edits
//   snackareas / snackarea INDEX COUNT / snackconfirm / snackcancel  separate confirmed area-counter edits
//   warps / warp SCENE on|off    read / change one live discovery flag (normal saves can retain it)
//   gallery [pictures|movies natural|locked|unlocked]  H003-only access tests, not progression edits
//   receipt / readiness         read-only progression receipt / interaction blockers
//   monsters [on|off]   list this scene's monsters; all monsters off (every scene) / back on
//   monster N|NAME on|off
//   ents                log the scene's entity list
//   event N NAME|0xID   pass event N to an entity in this scene (asset name as in the level file, or its ID), as a
//                       link would: e.g. 12 counts a counter down, 174 hurts an NPC, 37 kills one
//   boss hit|kill       hurt or kill the boss in this room the way its fight does, once the fight is under way (the
//                       speedrun timer splits on the death); the Green Ghost takes four hits, Scooby near him
//   textures            log the texture pack files drawn in this level (count, their names, then how many Xbox textures)
//   find NAME|off       draw that texture (pack file name, extension optional) solid magenta / back to normal
//   texreload           read the texture folders and packs again (files added, removed or edited); console.log lists
//                       them
//   freecam on|off      free camera (starts at the game camera)
//   cam X Y Z YAW PITCH free camera at this pose (degrees; pitch > 0 looks down)
//   camspin DEG         free camera turns DEG degrees every frame (0 stops; turns the free camera on)
//   cammove DX DY DZ    free camera moves this far every frame (world units; 0 0 0 stops)
//   cutscene            "cutscene yes|no control yes|no": recorded cutscene playing (devmenu_press.txt skips it), player
//                       has control (no during cutscenes and in-world camera pans)
//   csn [NAME]          list this scene's cutscenes / start one (e.g. cin_4): the PS2 cutscene plays when the
//                       launcher has copied it from a PS2 disc (hle/no100f_cutscene.cpp), otherwise the movie
//   perf                draw calls of the last frame + present timing (fps, average/p95 frame time)
//   mvview MODE [SCALE] motion vectors view: 0 off, 1 motion only, 2 over the picture; SCALE = pixels per frame for
//                       full color (turns the motion vectors on while it shows)
//   stageview MODE      scene stage view: 0 off, 1 tint (what is drawn before the stage is tinted blue), 2 depth,
//                       3 the ambient occlusion alone, 4 the ink outlines alone
//   lampfind KEY|off    Reimagined: gather the posts drawn with texture KEY (a level's old lamp posts) while the camera
//                       looks round; "lampfind" alone writes one "lamp X GROUND_Y Z" line per post to devmenu_lamps.txt
//   ao PERCENT          ambient occlusion strength for this run (0 off to 100; the setting is not changed)
//   ink LEVEL           ink outlines for this run: 0 off, 1 thin, 2 bold (the setting is not changed)
//   bloom PERCENT       bloom strength for this run (0 off to 100; the setting is not changed)
//   bloomview MODE      bloom view: 0 off, 1 the glow alone, 2 its source (the light draws alone)
//   lighttex add|del KEY | list | clear   the bloom's light textures for this run (texture pack names without .dds;
//                       no100f_light_textures.cpp), "list" to devmenu.log
//   stall [SECONDS]     hold the frame loop that long (default 15): tests the hang watchdog and crash reports
//   crash [segv|abort|ill|fpe]   crash the game that way (default segv): tests the crash handlers and crash reports
void PollCommandFile() {
    static uint32_t tick = 0;
    if (++tick % 30 != 0) return;
    std::ifstream in("devmenu.txt");
    if (!in) return;
    std::vector<std::string> lines;
    for (std::string l; std::getline(in, l);) lines.push_back(l);
    in.close();
    const bool busy = g_pendingSpot || g_sceneRequest.Active();
    if (!InPlay() || busy) {
        for (const std::string& l : lines) {
            std::istringstream ss(l);
            std::string cmd;
            if (!(ss >> cmd)) continue;
            const bool diagnostic = cmd == "warps" || cmd == "warp" || cmd == "gallery" ||
                                    cmd == "receipt" || cmd == "readiness" || IsPlayerCommand(cmd);
            if (cmd != "skip" && !(cmd == "scene" && !busy) && !diagnostic) return;  // wait for play
        }
    }
    std::remove("devmenu.txt");
    std::ofstream log("devmenu.log", std::ios::app);
    for (const std::string& l : lines) {
        std::istringstream ss(l);
        std::string cmd, arg;
        ss >> cmd;
        std::getline(ss >> std::ws, arg);
        g_status.clear();
        if (HandleProgressCommand(cmd, arg) || HandlePlayerCommand(cmd, arg)) {
        } else if (cmd == "receipt" || cmd == "readiness") {
            g_status = !arg.empty() ? "receipt/readiness take no arguments." :
                       cmd == "receipt" ? ProgressReceipt() : ReadinessText();
        } else if (cmd == "skip") {
            RequestSkip();
        } else if (cmd == "scene") {
            GoToScene(IdFromString(arg));
        } else if (cmd == "spot") {
            LoadSpots();
            g_status = "No spot named " + arg;
            if (const Spot* s = FindSpot(arg, CurrentSceneId())) GoToSpot(*s);
        } else if (cmd == "save") {
            LoadSpots();
            Spot s;
            if (ReadPlayer(s) && s.scene) {
                s.name = arg;
                AddCam(s);
                g_spots.push_back(s);
                SaveSpots();
                g_status = "Saved " + arg;
            }
        } else if (cmd == "stall") {
            // Test the hang watchdog (vi.cpp) and crash reports: hold the frame loop for N seconds (default 15).
            const int seconds = std::clamp(arg.empty() ? 15 : std::atoi(arg.c_str()), 1, 600);
            log << "stall " << seconds << " s" << std::endl;
            log.flush();
            std::this_thread::sleep_for(std::chrono::seconds(seconds));
            g_status = "Stalled " + std::to_string(seconds) + " s";
        } else if (cmd == "crash") {
            // Test the crash handlers and crash reports: segv (default), abort, ill or fpe.
            log << "crash " << (arg.empty() ? "segv" : arg) << std::endl;
            log.flush();
            if (arg == "abort") {
                std::abort();
            } else if (arg == "ill") {
                std::raise(SIGILL);
            } else if (arg == "fpe") {
                std::raise(SIGFPE);
            } else {
                *static_cast<volatile int*>(nullptr) = 0;
            }
        } else if (cmd == "where") {
            g_status = WhereText();
        } else if (cmd == "peek" || cmd == "frame") {
            uint32_t addr = 0, n = 64;
            if (cmd == "frame") {
                addr = Read32Or0(kPlayerFramePtr);
            } else {
                std::sscanf(arg.c_str(), "%x %u", &addr, &n);
            }
            char b[64];
            std::snprintf(b, sizeof b, "%08X:", addr);
            g_status = b;
            for (uint32_t i = 0; IsGuestPtr(addr) && i < n; ++i) {
                const uint32_t w = Read32Or0(addr + i * 4);
                std::snprintf(b, sizeof b, "%s+%02X %08X %g", i % 4 ? "  " : "\n  ", i * 4, w, ReadF(addr + i * 4));
                g_status += b;
            }
        } else if (cmd == "god") {
            SetGod(arg == "on");
            char b[64];
            std::snprintf(b, sizeof b, "god %s, TakeDamage %u, %zu words tinted", g_god ? "on" : "off",
                          Read32Or0(kTakeDamage), g_tintSaved.size());
            g_status = b;
        } else if (cmd == "powerups") {
            if (arg == "all") {
                SetAllPowerups(true);
            } else if (arg == "none") {
                SetAllPowerups(false);
            } else if (!arg.empty()) {
                SetPowerups(kAllPowerups, static_cast<uint32_t>(std::strtoul(arg.c_str(), nullptr, 16)));
            }
            g_status = PowerupList();
        } else if (cmd == "powerup") {
            std::istringstream as(arg);
            std::string name, state;
            as >> name >> state;
            const auto it = std::find_if(std::begin(kPowerupList), std::end(kPowerupList),
                                         [&](const Powerup& p) { return Lower(p.key) == Lower(name); });
            if (it == std::end(kPowerupList) || (state != "on" && state != "off")) {
                g_status = "powerup NAME on|off (" + arg + ")";
            } else {
                SetPowerup(*it, state == "on");
                g_status = PowerupList();
            }
        } else if (cmd == "monsters") {
            if (arg == "on" || arg == "off") SetAllMonstersOff(arg == "off");
            UpdateMonsters();
            g_status = MonsterList();
        } else if (cmd == "monster") {
            const size_t sp = arg.find_last_of(' ');
            Monster* m = sp == std::string::npos ? nullptr : FindMonster(arg.substr(0, sp));
            if (!m) {
                g_status = "No monster " + arg;
            } else {
                if (arg.substr(sp + 1) == "off") {
                    m->off = true;
                } else {
                    RestoreMonster(*m);
                }
                UpdateMonsters();
                g_status = MonsterList();
            }
        } else if (cmd == "texreload") {
            aurora_texture_replacement_reload();
            g_status = "Texture packs reloading (console.log lists them)";
        } else if (cmd == "textures") {
            RefreshLevelTextures();
            std::string names;
            size_t packs = 0, xbox = 0;
            for (const AuroraDrawnTexture& t : g_levelTextures) {
                xbox += t.xbox;
                if (!t.pack) continue;
                names += ' ';
                names += t.name;
                ++packs;
            }
            g_status = "pack textures drawn in this level (" + std::to_string(packs) + " of " +
                       std::to_string(g_levelTextures.size()) + "):" + names +
                       " | from Xbox textures: " + std::to_string(xbox);
            if (arg == "all") {  // "textures all": every texture drawn, with or without a pack file
                g_status += " | all:";
                for (const AuroraDrawnTexture& t : g_levelTextures) {
                    g_status += ' ';
                    g_status += t.name;
                }
            }
        } else if (cmd == "texhl") {  // "texhl KEY": draw that texture solid magenta; "texhl" alone: off
            aurora_texture_replacement_highlight(arg.c_str());
            g_status = arg.empty() ? "texture highlight off" : "highlighting " + arg;
        } else if (cmd == "cutout") {
#ifdef AURORA_HAS_CUTOUT_MODE
            if (!arg.empty()) aurora_set_cutout_mode(std::atoi(arg.c_str()));
            g_status = "cutout mode " + std::to_string(aurora_get_cutout_mode());
#else
            g_status = "cutout: not in this build";
#endif
        } else if (cmd == "cutscene") {
            g_status = std::string(CutscenePlaying() ? "cutscene yes" : "cutscene no") +
                       (Read32Or0(kPlayerControl) == 1 ? " control yes" : " control no");
        } else if (cmd == "perf") {
            AuroraPresentTiming t{};
            aurora_get_present_timing(&t);
            const AuroraStats* st = aurora_get_stats();
            char b[192];
            std::snprintf(b, sizeof b, "perf draws %u merged %u fps %.1f avg %.2f ms p95 %.2f ms jitter %.2f ms",
                          st ? st->drawCallCount : 0u, st ? st->mergedDrawCallCount : 0u, t.framesPerSecond,
                          t.averageFrameTimeMs, t.p95FrameTimeMs, t.jitterMs);
            g_status = b;
#ifdef AURORA_HAS_MOTION_VECTORS
        } else if (cmd == "mvview") {
            std::istringstream as(arg);
            int mode = 0;
            float scale = 0.0f;
            if (as >> mode) {
                as >> scale;
                aurora_set_motion_vector_view(mode, scale);
            }
            g_status = "motion vectors view " + std::to_string(aurora_get_motion_vector_view());
#endif
#ifdef AURORA_HAS_SCENE_STAGE
        } else if (cmd == "stageview") {
            aurora_set_scene_stage_view(std::atoi(arg.c_str()));
            g_status = "scene stage view " + std::to_string(aurora_get_scene_stage_view());
        } else if ((cmd == "reimagined" || cmd == "relight") && arg.rfind("quality", 0) == 0) {
            // "reimagined quality [0|1|2|low|medium|high]": for this run (F10's row saves it)
            const std::string level = arg.size() > 8 ? arg.substr(8) : "";
            int q = RuntimeConfigFile::ReimaginedQualityLevel(level);
            if (q < 0 && !level.empty() && level[0] >= '0' && level[0] <= '2') q = level[0] - '0';
            if (q >= 0) aurora_set_reimagined_quality(q);
            static constexpr const char* kNames[] = {"low", "medium", "high"};
            g_status = std::string("reimagined quality ") + kNames[std::clamp(aurora_get_reimagined_quality(), 0, 2)];
        } else if (cmd == "reimagined" || cmd == "relight") {  // Reimagined experiment: 0 | 1 | reload
            if (arg == "reload") ReloadReimaginedMoves();
            else {
                g_reimaginedStarted = true;
                g_reimaginedOn = std::atoi(arg.c_str()) != 0;
            }
            aurora_set_reimagined(arg == "reload" ? 2 : g_reimaginedOn ? 1 : 0);
            const int state = aurora_get_reimagined();
            g_status = state < 0 ? "reimagined: no file for this level"
                                 : std::string("reimagined ") + (state ? "on" : "off") +
                                       (arg == "reload" ? " (reloaded)" : "");
        } else if (cmd == "lampfind") {  // Reimagined: a level's old lamp posts, for its light file's "lamp" lines
            if (!arg.empty()) {
                aurora_find_texture_posts(arg == "off" ? "" : arg.c_str());
                g_status = arg == "off" ? "lampfind off" : "lampfind: gathering posts drawn with " + arg;
            } else {
                std::string report(aurora_found_posts(nullptr, 0) + 1, '\0');
                report.resize(aurora_found_posts(report.data(), report.size()));
                std::ofstream("devmenu_lamps.txt") << report;
                size_t posts = 0;
                for (size_t at = 0; (at = report.find("lamp ", at)) != std::string::npos; at += 5)
                    if (at == 0 || report[at - 1] == '\n') ++posts;
                g_status = "lampfind: " + std::to_string(posts) + " posts, in devmenu_lamps.txt";
            }
        } else if (cmd == "ao") {
            aurora_set_ambient_occlusion(static_cast<float>(std::atoi(arg.c_str())) / 100.0f);
            g_status = "ambient occlusion " + std::to_string(static_cast<int>(aurora_get_ambient_occlusion() * 100.0f + 0.5f)) + "%";
#endif
#ifdef AURORA_HAS_INK_OUTLINES
        } else if (cmd == "ink") {
            aurora_set_ink_outlines(std::atoi(arg.c_str()));
            g_status = "ink outlines " + std::to_string(aurora_get_ink_outlines());
#endif
#ifdef AURORA_HAS_BLOOM
        } else if (cmd == "bloom") {
            aurora_set_bloom(static_cast<float>(std::atoi(arg.c_str())) / 100.0f);
            g_status = "bloom " + std::to_string(static_cast<int>(aurora_get_bloom() * 100.0f + 0.5f)) + "%";
        } else if (cmd == "bloomview") {
            aurora_set_bloom_view(std::atoi(arg.c_str()));
            g_status = "bloom view " + std::to_string(aurora_get_bloom_view());
        } else if (cmd == "lighttex") {
            auto& list = no100f_light_textures::List();
            std::istringstream ss(arg);
            std::string op, key;
            ss >> op >> key;
            if (op == "add" && !key.empty()) {
                if (std::find(list.begin(), list.end(), key) == list.end()) list.push_back(key);
            } else if (op == "del" && !key.empty()) {
                list.erase(std::remove(list.begin(), list.end(), key), list.end());
            } else if (op == "clear") {
                list.clear();
            }
            if (op != "add" && op != "del" && op != "clear" && op != "list") {
                g_status = "lighttex add|del KEY | list | clear";
            } else {
                no100f_light_textures::Apply();
                g_status = "light textures (" + std::to_string(list.size()) + "):";
                for (const auto& k : list) g_status += " " + k;
            }
#endif
        } else if (cmd == "freecam") {
            SetFreecam(arg == "on");
        } else if (cmd == "cam") {
            FreeCam c;
            std::istringstream as(arg);
            if (as >> c.x >> c.y >> c.z >> c.yaw >> c.pitch) {
                c.on = true;
                c.yaw *= 3.14159265f / 180.0f;
                c.pitch *= 3.14159265f / 180.0f;
                g_cam = c;
                // The pose belongs to this scene (as with "freecam on"): ApplyFreecam turns it off elsewhere.
                g_camScene = CurrentScenePtr();
                g_camSceneId = CurrentSceneId();
                g_status = "Free camera at " + arg;
            } else {
                g_status = "cam X Y Z YAW PITCH";
            }
        } else if (cmd == "camspin") {
            g_camSpinDegrees = arg.empty() ? 0.0f : static_cast<float>(std::atof(arg.c_str()));
            if (g_camSpinDegrees != 0.0f && !g_cam.on) SetFreecam(true);
            g_status = "camera spin " + std::to_string(g_camSpinDegrees) + " degrees per frame" +
                       (g_cam.on ? "" : " (no free camera here)");
            if (!g_cam.on) ClearCamMotion();
        } else if (cmd == "cammove") {
            std::istringstream as(arg);
            float dx = 0.0f, dy = 0.0f, dz = 0.0f;
            as >> dx >> dy >> dz;
            g_camMove[0] = dx;
            g_camMove[1] = dy;
            g_camMove[2] = dz;
            if ((dx != 0.0f || dy != 0.0f || dz != 0.0f) && !g_cam.on) SetFreecam(true);
            g_status = "camera move " + arg + " per frame" + (g_cam.on ? "" : " (no free camera here)");
            if (!g_cam.on) ClearCamMotion();
        } else if (cmd == "find") {
            std::string name = Lower(arg);
            for (const char* ext : {".dds", ".png"})
                if (name.size() > 4 && name.compare(name.size() - 4, 4, ext) == 0) name.resize(name.size() - 4);
            SetFind(name == "off" ? "" : name);
        } else if (cmd == "ents") {
            const uint32_t scene = CurrentScenePtr();
            const uint32_t list = scene ? Read32Or0(scene + 0x78) : 0, count = scene ? Read32Or0(scene + 0x74) : 0;
            char b[160];
            std::snprintf(b, sizeof b, "%u bases at %08X; typed +1A8 %08X x%u, +1AC %08X x%u", count, list,
                          Read32Or0(scene + 0x1A8), Read32Or0(scene + 0xFC), Read32Or0(scene + 0x1AC), Read32Or0(scene + 0x100));
            g_status = b;
            for (uint32_t i = 0; IsGuestPtr(list) && i < count && i < 4000; ++i) {
                const uint32_t base = Read32Or0(list + i * 4);
                const uint32_t asset = Read32Or0(base + 0x10), frame = Read32Or0(base + 0x40);
                std::snprintf(b, sizeof b, "\n  %4u %08X id %08X type %02X flags %04X asset %08X frame %08X pos %.2f %.2f %.2f", i, base,
                              Read32Or0(base), Read32Or0(base + 4) >> 24, (Read32Or0(base + 4) >> 0) & 0xFFFF, asset, frame,
                              IsGuestPtr(frame) ? ReadF(frame + 0x30) : 0.f, IsGuestPtr(frame) ? ReadF(frame + 0x34) : 0.f,
                              IsGuestPtr(frame) ? ReadF(frame + 0x38) : 0.f);
                g_status += b;
            }
        } else if (cmd == "event") {
            std::istringstream as(arg);
            uint32_t event = 0;
            std::string target;
            if (!(as >> event) || !std::getline(as >> std::ws, target) || target.empty()) {
                g_status = "usage: event NUMBER NAME|0xID";
            } else {
                const uint32_t id = EntityIdFromText(target), base = FindEntity(id);
                char b[160];
                std::snprintf(b, sizeof b, "event %u -> %s (%08X): %s", event, target.c_str(), id,
                              !base ? "not in this scene" : SendEntityEvent(base, event) ? "sent" : "no game thread");
                g_status = b;
            }
        } else if (cmd == "boss") {
            // The boss in this room, hurt or killed with the events its own fight sends (links in the level files,
            // 2026-11-27). A hit is what one hit of the fight sends the boss (a button under the Black Knight also
            // counts his health counter down). A kill counts the fight's own counters down to zero, so the level's
            // links do the rest: the Black Knight's health counter, Redbeard's anchor counter. The Mastermind dies of
            // one hurt (his zap). The Green Ghost ignored his hurt counters (2026-11-27 test) but died of four direct
            // hurts a few seconds apart with Scooby beside him, so his kill is one hurt, repeated.
            // Each boss's fight has to be under way first (its intro played; event 5 to TRIG_START_CIN2_01A in o008
            // or START CINEMATIC TRIG in g009 plays it; w028 and s005 play theirs on arrival).
            using namespace no100f_speedrun;
            struct Fight {
                Boss boss;
                std::vector<uint32_t> hit;           // events a hit sends the boss
                const char* hitCounter;              // a counter a hit counts down by one, or null
                std::vector<const char*> counters;   // counters a kill counts down to zero
            };
            static const Fight kFights[] = {
                {Boss::BlackKnight, {kEventHurt}, "BK_HEALTH_CNTR", {"BK_HEALTH_CNTR"}},
                {Boss::GreenGhost, {kEventHurt}, nullptr, {}},
                {Boss::Redbeard, {177, kEventHurt}, nullptr, {"ANCHORFALL_CNTR"}},
                {Boss::Mastermind, {kEventHurt}, nullptr, {}},
            };
            const BossInfo* boss = nullptr;
            uint32_t base = 0;
            for (const auto& info : kBosses)
                if ((base = FindEntity(AssetId(info.npc))) != 0) { boss = &info; break; }
            const std::string what = Lower(arg);
            if (!boss) {
                g_status = "boss: no boss in this scene";
            } else if (what != "hit" && what != "kill") {
                g_status = "usage: boss hit|kill";
            } else {
                const Fight& fight = kFights[size_t(boss->boss)];
                int sent = 0, failed = 0;
                auto send = [&](uint32_t entity, uint32_t event) { (SendEntityEvent(entity, event) ? sent : failed)++; };
                if (what == "hit" || fight.counters.empty()) {
                    for (uint32_t event : fight.hit) send(base, event);
                    if (fight.hitCounter) send(FindEntity(AssetId(fight.hitCounter)), 12);
                } else {
                    for (const char* name : fight.counters) {
                        // Reset (10) to the count it starts with (its asset, +8), then count down (a counter that ran
                        // out ignores more), so a kill can be repeated.
                        const uint32_t counter = FindEntity(AssetId(name)), asset = Read32Or0(counter + 0x10);
                        const uint32_t count = IsGuestPtr(asset) ? Read32Or0(asset + 8) >> 16 : 0;
                        if (!counter || count == 0 || count > 16) { ++failed; continue; }
                        send(counter, 10);
                        for (uint32_t i = 0; i < count; ++i) send(counter, 12);
                    }
                }
                g_status = "boss " + what + " " + boss->name + ": " + std::to_string(sent) + " events sent" +
                           (failed ? ", " + std::to_string(failed) + " failed" : "") +
                           (boss->boss == Boss::GreenGhost ? " (one hit: he takes four, a few seconds apart, with "
                                                             "Scooby near him)" : "");
            }
        } else if (cmd == "csn") {
            // Cutscene managers are found by the CSN they name (asset +0x10, its +8 = xStrHash of the cutscene name).
            static const char* const kNames[] = {"cin_1", "cin_2", "cin_3", "cin_4", "cin_5", "cin_6", "cin_7",
                                                 "cin_8", "cin_9", "cin_10", "cin_11", "cin_sh_barrel", "cin_mm_scare",
                                                 "cin_mm_post_death"};
            auto hash = [](const std::string& s) {
                uint32_t h = 0;
                for (char c : s) h = h * 131 + uint32_t(std::toupper(static_cast<unsigned char>(c)));
                return h;
            };
            const uint32_t scene = CurrentScenePtr();
            const uint32_t list = scene ? Read32Or0(scene + 0x78) : 0, count = scene ? Read32Or0(scene + 0x74) : 0;
            uint32_t found = 0;
            g_status = "cutscenes here:";
            for (uint32_t i = 0; IsGuestPtr(list) && i < count && i < 4000; ++i) {
                const uint32_t base = Read32Or0(list + i * 4), asset = Read32Or0(base + 0x10);
                if (!IsGuestPtr(asset)) continue;
                const uint32_t csn = Read32Or0(asset + 8);
                for (const char* n : kNames) {
                    if (hash(n) != csn) continue;
                    g_status += std::string(" ") + n;
                    if (Lower(arg) == n) found = base;
                }
            }
            if (!arg.empty()) {
                if (found) No100f_CutsceneRequestStart(found);
                g_status = found ? "csn " + Lower(arg) + " started" : "csn: no " + arg + " here (" + g_status + ")";
            }
        } else if (cmd == "tp") {
            Spot s;
            float yawDeg = 0;
            std::istringstream as(arg);
            if (ReadPlayer(s) && (as >> s.x >> s.y >> s.z)) {
                if (as >> yawDeg) s.yaw = yawDeg * 3.14159265f / 180.0f;
                s.name = "tp";
                GoToSpot(s);
            }
        }
        log << l << " -> " << g_status << "\n";
    }
}

void DrawStatus() {
    const uint32_t id = CurrentSceneId();
    ImGui::Text("Level: %s", id ? SceneName(id).c_str() : "-");
    Spot here;
    if (ReadPlayer(here))
        ImGui::Text("Scooby: %.2f %.2f %.2f  yaw %.1f deg", here.x, here.y, here.z, here.yaw * 180.0f / 3.14159265f);
    ImGui::Text("Game mode %X state %u%s", Read32Or0(kGameMode), Read32Or0(kGameState), InPlay() ? " (in play)" : "");
    ImGui::BeginDisabled(!SkippableSequence());
    const char* skipLabel = CutscenePlaying() ? "Skip cutscene (A)"
                            : Read32Or0(kGameState) == 1 ? "Exit attract demo (Start)"
                                                         : "Skip title intro (Start)";
    if (ImGui::Button(skipLabel)) RequestSkip();
    ImGui::EndDisabled();
    if (g_skipRequest.Active()) ImGui::TextDisabled("Waiting for the game's skip window...");
    if (g_sceneRequest.Active() || g_pendingSpot) {
        ImGui::SameLine();
        ImGui::BeginDisabled(g_sceneRequest.Submitted());
        if (ImGui::Button("Cancel travel")) {
            g_sceneRequest.Cancel();
            g_pendingSpot = false;
            g_status = "Pending debug travel canceled.";
        }
        ImGui::EndDisabled();
        if (g_sceneRequest.Submitted()) ImGui::TextDisabled("A load already started; let it finish normally.");
    }
    bool god = g_god;
    if (OverlayTheme::Toggle("God mode (no damage, green Scooby)", &god)) SetGod(god);
    bool cam = g_cam.on;
    if (OverlayTheme::Toggle("Free camera", &cam)) SetFreecam(cam);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Pad: left stick move, right stick look, LT/RT down/up, hold A fast, B slow.\n"
                          "Keys: WASD, Q/E down/up, arrows look, Shift fast, Ctrl slow.\n"
                          "Scooby stays put. Spots saved now keep the camera.");
    if (g_cam.on) {
        ImGui::SameLine();
        ImGui::TextDisabled("%.1f %.1f %.1f  yaw %.0f pitch %.0f", g_cam.x, g_cam.y, g_cam.z,
                            g_cam.yaw * 180.0f / 3.14159265f, g_cam.pitch * 180.0f / 3.14159265f);
    }
#ifdef AURORA_HAS_SCENE_STAGE
    {
        // Where the solid scene ends in each frame (effects on the solid scene, such as ambient occlusion, run there).
        static const char* const kStageViews[] = {"Off", "Tint", "Depth", "Occlusion", "Outlines"};
        int stage = aurora_get_scene_stage_view();
        ImGui::SetNextItemWidth(OverlayTheme::Px(160.0f));
        if (ImGui::Combo("Scene stage view", &stage, kStageViews, 5)) aurora_set_scene_stage_view(stage);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Tint: everything drawn before the scene stage turns blue; fog, particles, glow and the HUD\n"
                              "drawn after it keep their colour. Depth: the solid scene's distance (near = white).\n"
                              "Occlusion: the ambient occlusion alone (white = none), at full strength.\n"
                              "Outlines: the ink outlines alone (Bold when they are off).");
    }
#endif
#ifdef AURORA_HAS_BLOOM
    {
        // What the bloom makes glow: what the game draws see-through over its solid scene.
        static const char* const kBloomViews[] = {"Off", "Glow", "Source"};
        int bloomView = aurora_get_bloom_view();
        ImGui::SetNextItemWidth(OverlayTheme::Px(160.0f));
        if (ImGui::Combo("Bloom view", &bloomView, kBloomViews, 3)) aurora_set_bloom_view(bloomView);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Glow: the bloom alone over black, at full strength.\n"
                              "Source: what glows (what the see-through world draws added over the solid scene).");
    }
#endif
#ifdef AURORA_HAS_MOTION_VECTORS
    {
        // The motion vectors as color (they are made while this or motion blur needs them).
        static const char* const kViews[] = {"Off", "Motion only", "Over the picture"};
        int view = aurora_get_motion_vector_view();
        float scale = aurora_get_motion_vector_view_scale();
        ImGui::SetNextItemWidth(OverlayTheme::Px(160.0f));
        if (ImGui::Combo("Motion vectors view", &view, kViews, 3)) aurora_set_motion_vector_view(view, 0.0f);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Grey (or the picture) = still; hue = direction the surface came from, saturation = speed.\n"
                              "Red: from the right, green-yellow: from below, cyan: from the left, blue-purple: from above.");
        if (view != 0) {
            ImGui::SameLine();
            ImGui::SetNextItemWidth(OverlayTheme::Px(120.0f));
            if (ImGui::SliderFloat("px for full color", &scale, 1.0f, 64.0f, "%.0f")) aurora_set_motion_vector_view(view, scale);
        }
    }
#endif
    bool recordAudio = RuntimeConfigFile::RecordAudio();
    if (OverlayTheme::Toggle("Record audio (F3 videos)", &recordAudio)) RuntimeConfigFile::SetRecordAudio(recordAudio);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("F3 starts / stops a video of the game (Videos folder, needs ffmpeg).\n"
                          "On: the video has the game's sound (before the volume and mute settings).\n"
                          "Applies to the next recording.");
    bool captureOverlay = RuntimeConfigFile::CaptureOverlay();
    if (OverlayTheme::Toggle("Menus in screenshots and videos", &captureOverlay))
        RuntimeConfigFile::SetCaptureOverlay(captureOverlay);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("On: F2 screenshots and F3 videos show this menu, the F10 board and notices.\n"
                          "Off: only the DEV stamp with the build. The REC light is never recorded.");
    if (!g_status.empty()) {
        const float maxHeight = ImGui::GetTextLineHeightWithSpacing() * 4.0f;
        const float wrapWidth = std::max(1.0f, ImGui::GetContentRegionAvail().x);
        if (ImGui::CalcTextSize(g_status.c_str(), nullptr, false, wrapWidth).y > maxHeight) {
            ImGui::TextDisabled("Command output (scroll for full readout)");
            if (ImGui::BeginChild("##command-output", ImVec2(0.0f, maxHeight),
                                  ImGuiChildFlags_AlwaysUseWindowPadding))
                ImGui::TextWrapped("%s", g_status.c_str());
            ImGui::EndChild();
        } else {
            ImGui::TextWrapped("%s", g_status.c_str());
        }
    }
}

void DrawSpots() {
    LoadSpots();
    ImGui::SetNextItemWidth(OverlayTheme::Px(220.0f));
    ImGui::InputTextWithHint("##spotname", "spot name", g_newSpotName, sizeof g_newSpotName);
    ImGui::SameLine();
    if (ImGui::Button("Save current spot")) {
        Spot s;
        if (ReadPlayer(s) && s.scene) {
            s.name = g_newSpotName[0] ? g_newSpotName : Lower(IdString(s.scene)) + " spot " + std::to_string(g_spots.size() + 1);
            AddCam(s);
            g_spots.push_back(s);
            SaveSpots();
            g_newSpotName[0] = 0;
            g_status = "Saved " + s.name;
        } else {
            g_status = "Player not found.";
        }
    }
    OverlayTheme::Toggle("This level only", &g_thisSceneOnly);
    const uint32_t cur = CurrentSceneId();
    int erase = -1;
    if (ImGui::BeginTable("spots", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
        for (int i = 0; i < static_cast<int>(g_spots.size()); ++i) {
            const Spot& s = g_spots[i];
            if (g_thisSceneOnly && s.scene != cur) continue;
            ImGui::PushID(i);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (ImGui::SmallButton("Go")) GoToSpot(s);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(Lower(IdString(s.scene)).c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(s.name.c_str());
            ImGui::TableNextColumn();
            if (ImGui::SmallButton("Delete")) erase = i;
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (erase >= 0) {
        g_spots.erase(g_spots.begin() + erase);
        SaveSpots();
    }
}

void DrawScenes() {
    LoadLevels();
    ImGui::TextDisabled("Spawns at the level's start position.");
    ImGui::TextWrapped("One transfer at a time. Paused/cutscene requests wait for normal play; travel turns free camera off.");
    const uint32_t cur = CurrentSceneId();
    for (const Level& level : g_levels) {
        if (!ImGui::TreeNode(level.title.c_str())) continue;
        for (const Scene& scene : level.scenes) {
            ImGui::PushID(static_cast<int>(scene.id));
            if (ImGui::Selectable(scene.label.c_str(), scene.id == cur)) GoToScene(scene.id);
            ImGui::PopID();
        }
        ImGui::TreePop();
    }
}

void DrawMonsters() {
    bool allOff = g_allMonstersOff;
    if (OverlayTheme::Toggle("All monsters off (every level)", &allOff)) SetAllMonstersOff(allOff);
    ImGui::TextDisabled("Off = frozen and parked off-map. Per-monster switches reset on a level change.");
    if (!InPlay()) {
        ImGui::TextDisabled("Not in play.");
        return;
    }
    if (g_monsters.empty()) ImGui::TextDisabled("No monsters in this level.");
    ImGui::BeginDisabled(g_allMonstersOff);
    if (ImGui::BeginTable("monsters", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
        for (size_t i = 0; i < g_monsters.size(); ++i) {
            Monster& m = g_monsters[i];
            ImGui::PushID(static_cast<int>(i));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            bool on = !m.off;
            if (OverlayTheme::Toggle(m.name.c_str(), &on)) {
                if (on) {
                    RestoreMonster(m);
                } else {
                    ParkMonster(m, i);
                }
            }
            ImGui::TableNextColumn();
            ImGui::TextDisabled("%08X", m.asset);
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::EndDisabled();
}

void DrawPowerups() {
    if (ImGui::Button("Unlock all")) SetAllPowerups(true);
    ImGui::SameLine();
    if (ImGui::Button("Lock all")) SetAllPowerups(false);
    ImGui::SameLine();
    ImGui::TextDisabled("mask %04X", Powerups() & kAllPowerups);
    ImGui::TextDisabled("Unlock all leaves unused powers unchanged.\nLock all clears them too.");
    ImGui::TextWrapped("Changes take effect at once and stay through level changes. A new game or a loaded save "
                       "replaces them.");
    if (Read32Or0(kGameMode) != 0xB) ImGui::TextDisabled("Not in a game: starting one resets these.");
    bool unusedHeading = false;
    for (const auto& power : kPowerupList) {
        if (power.unused && !unusedHeading) {
            ImGui::Separator();
            ImGui::TextUnformatted(kUnusedPowerupHeading);
            unusedHeading = true;
        }
        ImGui::PushID(power.key);
        bool on = HasPowerup(power);
        if (OverlayTheme::Toggle(power.label, &on)) SetPowerup(power, on);
        ImGui::PopID();
    }
}

void DrawPlayer() {
    PlayerStats snapshot;
    bool readable;
    const char* reason = PlayerReason(snapshot, &readable);
    if (!reason && !g_playerInputsReady) {
        g_healthInput = static_cast<int>(snapshot.health);
        g_snacksInput = snapshot.snacks <= kDiagnosticSnackLimit ? static_cast<int>(snapshot.snacks) : 0;
        SnackAreas areas{};
        g_snackAreaInput = g_snackConfirmation.active ? static_cast<int>(g_snackConfirmation.value) :
                          ReadSnackAreas(ProgressRead, areas) ?
                          static_cast<int>(areas[static_cast<size_t>(g_snackArea)].collected) : 0;
        g_playerInputsReady = true;
    }
    if (ImGui::CollapsingHeader("Health and balance", ImGuiTreeNodeFlags_DefaultOpen)) {
        if (reason) ImGui::TextWrapped("Unavailable: %s", reason);
        if (readable) ImGui::Text("Health %u/5 | Spendable snacks %u", snapshot.health, snapshot.snacks);
        ImGui::TextWrapped("One-time edits, not damage simulation. No kill/resurrection or automatic save.");
        ImGui::BeginDisabled(reason != nullptr);
        ImGui::SetNextItemWidth(OverlayTheme::Px(150));
        ImGui::InputInt("Health (1..5)", &g_healthInput, 1, 1);
        ImGui::BeginDisabled(g_healthInput < 1 || g_healthInput > 5);
        if (ImGui::Button("Set health")) {
            g_status = ChangePlayerStat(PlayerStat::Health, static_cast<uint32_t>(g_healthInput));
            ProgressLog("health", g_status);
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Restore to 5")) {
            g_status = ChangePlayerStat(PlayerStat::Health, 5);
            ProgressLog("health 5", g_status);
        }
        ImGui::SetNextItemWidth(OverlayTheme::Px(150));
        ImGui::InputInt("Spendable snacks", &g_snacksInput);
        ImGui::TextDisabled("0..99999: diagnostic input limit, not the game's maximum.");
        ImGui::BeginDisabled(g_snacksInput < 0 || g_snacksInput > static_cast<int>(kDiagnosticSnackLimit));
        if (ImGui::Button("Set snack balance")) {
            g_status = ChangePlayerStat(PlayerStat::Snacks, static_cast<uint32_t>(g_snacksInput));
            ProgressLog("snacks", g_status);
        }
        ImGui::EndDisabled();
        ImGui::EndDisabled();
        ImGui::TextWrapped("Balance edits leave collection totals and galleries unchanged. A later normal save can retain them.");
    }
    if (ImGui::CollapsingHeader("Power-ups")) DrawPowerups();
    if (ImGui::CollapsingHeader("Collected-snack progression")) {
        ImGui::TextWrapped("Advanced counter diagnostic. Can change natural picture-gallery access and persist in a "
                           "later normal save. Does NOT collect/remove/respawn physical snacks or reconcile "
                           "scene-local pickup statistics. Balance stays unchanged. Reopen galleries to refresh.");
        SnackAreas areas{};
        if (reason) ImGui::TextWrapped("Unavailable: %s", reason);
        else if (!ReadSnackAreas(ProgressRead, areas))
            ImGui::TextWrapped("Unavailable: unreadable/modified area schema or unsupported counts/targets.");
        else {
            const auto selected = static_cast<uint32_t>(g_snackArea);
            if (ImGui::BeginCombo("Area", SnackAreaLabel(selected, areas[selected]).c_str())) {
                for (uint32_t i = 1; i < areas.size(); ++i) {
                    if (ImGui::Selectable(SnackAreaLabel(i, areas[i]).c_str(), i == selected) && i != selected) {
                        g_snackArea = static_cast<int>(i);
                        g_snackAreaInput = static_cast<int>(areas[i].collected);
                        if (g_snackConfirmation.active) {
                            g_snackConfirmation.Clear();
                            g_status = "Collected-snack confirmation cancelled: selected area changed.";
                            ProgressLog("snackcancel", g_status);
                        }
                    }
                }
                ImGui::EndCombo();
            }
            const auto& area = areas[static_cast<size_t>(g_snackArea)];
            uint32_t sum = 0;
            for (size_t i = 1; i < areas.size(); ++i) sum += areas[i].collected;
            ImGui::Text("Collected %u / live target %u | All real areas (sum) %u", area.collected, area.target, sum);
            ImGui::SetNextItemWidth(OverlayTheme::Px(150));
            if (ImGui::InputInt("Area collected count", &g_snackAreaInput) && g_snackConfirmation.active) {
                g_snackConfirmation.Clear();
                g_status = "Collected-snack confirmation cancelled: requested count changed.";
                ProgressLog("snackcancel", g_status);
            }
            ImGui::BeginDisabled(g_snackAreaInput < 0 || static_cast<uint32_t>(g_snackAreaInput) > area.target);
            if (ImGui::Button("Review progression change")) {
                g_status = StageSnackArea(static_cast<uint32_t>(g_snackArea), static_cast<uint32_t>(g_snackAreaInput));
                ProgressLog("snackarea", g_status);
            }
            ImGui::EndDisabled();
            if (g_snackConfirmation.active) {
                ImGui::TextWrapped("Confirm %s: %u -> %u collected. Affects galleries; later saves can retain it.",
                                   SnackAreaLabel(g_snackConfirmation.area, areas[g_snackConfirmation.area]).c_str(),
                                   g_snackConfirmation.before, g_snackConfirmation.value);
                if (ImGui::Button("Confirm collected progression")) {
                    g_status = ConfirmSnackArea();
                    ProgressLog("snackconfirm", g_status);
                }
                ImGui::SameLine();
                if (ImGui::Button("Cancel progression change")) {
                    g_snackConfirmation.Clear();
                    g_status = "Collected-snack confirmation cancelled.";
                    ProgressLog("snackcancel", g_status);
                }
            }
        }
    }
}

// Scenes from the level table (menus and boot aren't scenes you can load into or mark).
bool IsPlayable(uint32_t id) {
    for (const Level& level : g_levels)
        for (const Scene& scene : level.scenes)
            if (scene.id == id) return true;
    return false;
}

// Texture log (Textures tab checkbox, or NO100F_TEXLOG=1 at start): every texture's draw states go to
// Play\devmenu_texlog.csv (aurora gx.cpp), rows tagged with the scene ("none" before a level is loaded).
bool g_texLog = [] {
    const char* v = std::getenv("NO100F_TEXLOG");
    return v != nullptr && *v != '\0' && std::string(v) != "0";
}();

void UpdateTexLog() {
    static std::string last;
    const uint32_t scene = CurrentSceneId();
    const std::string want = !g_texLog ? "" : scene ? Lower(IdString(scene)) : "none";
    if (want == last) return;
    last = want;
    aurora_texture_log(want.c_str());
}

// Textures tab: every texture drawn in this level, with "HD" for those drawn from a texture pack file. Clicking one draws
// it solid magenta wherever it is used (Find), so you can see where it goes.
void DrawTextures() {
    if (ImGui::Button("Reload texture packs")) {
        aurora_texture_replacement_reload();
        g_status = "Texture packs reloading (console.log lists them)";
    }
    OverlayTheme::Toggle("Log every texture (devmenu_texlog.csv)", &g_texLog);
#ifdef AURORA_HAS_CUTOUT_MODE
    // Branches with aurora's cut-out modes (feat/hd-cutout-twopass): switch live to compare.
    static const char* const kCutoutModes[] = {"Game (alpha > 0)", "Cut (HD: alpha > 127)", "Two-pass (HD)",
                                               "Two-pass (all textures)"};
    int cutout = aurora_get_cutout_mode();
    ImGui::SetNextItemWidth(OverlayTheme::Px(220.0f));
    if (ImGui::Combo("Cut-outs (F7 cycles)", &cutout, kCutoutModes, 4)) aurora_set_cutout_mode(cutout);
#endif
    RefreshLevelTextures();
    static char filter[64] = "";
    static bool packOnly = false;
    ImGui::SetNextItemWidth(OverlayTheme::Px(220.0f));
    ImGui::InputTextWithHint("##filter", "Filter by name", filter, sizeof filter);
    ImGui::SameLine();
    OverlayTheme::Toggle("Pack textures only", &packOnly);
    const size_t packs = std::count_if(g_levelTextures.begin(), g_levelTextures.end(),
                                       [](const AuroraDrawnTexture& t) { return t.pack; });
    const size_t xbox = std::count_if(g_levelTextures.begin(), g_levelTextures.end(),
                                      [](const AuroraDrawnTexture& t) { return t.xbox; });
    if (xbox > 0) {
        ImGui::TextDisabled("%zu drawn in this level: %zu from texture packs (HD), %zu from your Xbox textures (Xbox).",
                            g_levelTextures.size(), packs, xbox);
    } else {
        ImGui::TextDisabled("%zu drawn in this level, %zu from texture packs (HD).", g_levelTextures.size(), packs);
    }
    ImGui::TextDisabled("Click one to draw it magenta.");
    const ImVec4 kMagenta(1.0f, 0.4f, 1.0f, 1.0f);
    if (!g_findName.empty()) {
        ImGui::TextColored(kMagenta, "Finding %s", g_findName.c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("Find off")) SetFind("");
    }
    if (g_levelTextures.empty()) {
        ImGui::TextWrapped("Nothing drawn yet in this level.");
        return;
    }
    const std::string needle = Lower(filter);
    constexpr ImGuiTableFlags kTableFlags =
        ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollX | ImGuiTableFlags_ScrollY;
    if (!ImGui::BeginTable("leveltextures", 3, kTableFlags)) return;
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("From");
    ImGui::TableSetupColumn("Texture");
    ImGui::TableSetupColumn("Size");
    ImGui::TableHeadersRow();
    for (size_t i = 0; i < g_levelTextures.size(); ++i) {
        const AuroraDrawnTexture& t = g_levelTextures[i];
        if (packOnly && !t.pack) continue;
        if (!needle.empty() && std::strstr(t.name, needle.c_str()) == nullptr) continue;
        ImGui::PushID(static_cast<int>(i));
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        if (t.pack) {
            ImGui::TextColored(ImVec4(0.45f, 0.86f, 0.45f, 1.0f), "HD");
        } else if (t.xbox) {
            ImGui::TextColored(ImVec4(0.5f, 0.72f, 1.0f, 1.0f), "Xbox");
        }
        ImGui::TableNextColumn();
        const bool finding = g_findName == t.name;
        if (finding) ImGui::PushStyleColor(ImGuiCol_Text, kMagenta);
        if (ImGui::Selectable(t.name, finding, ImGuiSelectableFlags_SpanAllColumns)) SetFind(finding ? "" : t.name);
        if (finding) ImGui::PopStyleColor();
        if (ImGui::IsItemHovered()) {
            std::string tip = t.pack   ? "Drawn from a texture pack file"
                              : t.xbox ? "Drawn from your Xbox textures"
                                       : "The game's own texture";
            if ((t.pack || t.xbox) && t.file_width) tip += " (" + std::to_string(t.file_width) + "x" + std::to_string(t.file_height) + ")";
            if (t.versions > 1)
                tip += "\nThe game rewrites it while drawing (" + std::to_string(t.versions) +
                       " versions so far): Find only catches the version it was clicked on.";
            ImGui::SetTooltip("%s", tip.c_str());
        }
        ImGui::TableNextColumn();
        ImGui::Text("%ux%u", t.width, t.height);
        if (t.versions > 1) {
            ImGui::SameLine();
            ImGui::TextDisabled("x%u", t.versions);
        }
        ImGui::PopID();
    }
    ImGui::EndTable();
}

// While Find is on: a label at the bottom centre (also with the menu closed); takes no input or focus.
void DrawFindToast() {
    if (g_findName.empty()) return;
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y - 40.0f),
                            ImGuiCond_Always, ImVec2(0.5f, 1.0f));
    ImGui::SetNextWindowBgAlpha(0.75f);
    constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                        ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove |
                                        ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoSavedSettings |
                                        ImGuiWindowFlags_NoDocking;
    if (ImGui::Begin("##devmenu_find", nullptr, kFlags))
        ImGui::TextColored(ImVec4(1.0f, 0.4f, 1.0f, 1.0f), "Finding %s: drawn solid magenta", g_findName.c_str());
    ImGui::End();
}

// F7 (branches with aurora's cut-out modes): cycle the mode, shown for 2 s at the bottom of the screen.
uint64_t g_cutoutToastUntil = 0;

void CycleCutoutMode() {
#ifdef AURORA_HAS_CUTOUT_MODE
    aurora_set_cutout_mode((aurora_get_cutout_mode() + 1) % 4);
    g_cutoutToastUntil = SDL_GetTicks() + 2000;
#endif
}

void DrawCutoutToast() {
#ifdef AURORA_HAS_CUTOUT_MODE
    if (SDL_GetTicks() >= g_cutoutToastUntil) return;
    static const char* const kNames[] = {"Game (alpha > 0)", "Cut (HD: alpha > 127)", "Two-pass (HD)",
                                         "Two-pass (all textures)"};
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y - 80.0f),
                            ImGuiCond_Always, ImVec2(0.5f, 1.0f));
    ImGui::SetNextWindowBgAlpha(0.75f);
    constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                        ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove |
                                        ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoSavedSettings |
                                        ImGuiWindowFlags_NoDocking;
    if (ImGui::Begin("##devmenu_cutout", nullptr, kFlags))
        ImGui::Text("Cut-outs: %d %s", aurora_get_cutout_mode(), kNames[aurora_get_cutout_mode() & 3]);
    ImGui::End();
#endif
}

// Button presses for scripts, also while a cutscene plays (devmenu.txt is read only in play): every 30 frames
// "devmenu_press.txt" is read and deleted; each line "BUTTON[+BUTTON...] [FRAMES] [cutscene]" (a b x y z start up down
// left right, default 10 frames) is held on pad 1 for that many frames, lines one after another. "cutscene": only if a
// recorded cutscene is playing then (A skips it after a few seconds; in play A jumps). Logged to devmenu.log.
struct Press {
    uint16_t buttons;
    int frames;
};
std::vector<Press> g_presses;
int g_pressFrames = 0;  // frames the front press has been held

uint16_t PressBits(const std::string& names) {
    static const std::map<std::string, uint16_t> kBits{
        {"a", PAD_BUTTON_A},       {"b", PAD_BUTTON_B},       {"x", PAD_BUTTON_X},         {"y", PAD_BUTTON_Y},
        {"z", PAD_TRIGGER_Z},      {"start", PAD_BUTTON_START}, {"up", PAD_BUTTON_UP},     {"down", PAD_BUTTON_DOWN},
        {"left", PAD_BUTTON_LEFT}, {"right", PAD_BUTTON_RIGHT}};
    uint16_t bits = 0;
    std::istringstream ss(names);
    for (std::string n; std::getline(ss, n, '+');) {
        const auto it = kBits.find(Lower(n));
        if (it == kBits.end()) return 0;
        bits |= it->second;
    }
    return bits;
}

void UpdatePresses() {
    static uint32_t tick = 0;
    if (++tick % 30 == 0) {
        if (std::ifstream in{"devmenu_press.txt"}) {
            std::ofstream log("devmenu.log", std::ios::app);
            for (std::string l; std::getline(in, l);) {
                std::istringstream ss(l);
                std::string names;
                int frames = 10;
                std::string when;
                if (!(ss >> names)) continue;
                ss >> frames >> when;
                const uint16_t bits = PressBits(names);
                const bool skip = when == "cutscene" && !CutscenePlaying();
                if (bits && frames > 0 && !skip) g_presses.push_back({bits, frames});
                log << "press " << l << " -> " << (!bits ? "unknown button" : skip ? "skipped (no cutscene)" : "queued") << "\n";
            }
            in.close();
            std::remove("devmenu_press.txt");
        }
    }
    if (!g_presses.empty() && ++g_pressFrames > g_presses.front().frames) {
        g_presses.erase(g_presses.begin());
        g_pressFrames = 0;
    }
}

} // namespace

void GalleryConditionalCallback(CpuContext* ctx) {
    const uint32_t target = static_cast<uint32_t>(ctx->gpr[4]);
    const uint32_t event = static_cast<uint32_t>(ctx->gpr[5]);
    GalleryRule rule = GalleryRule::Natural;
    if (Enabled() && event == 0x3C) {
        ObserveGallery();
        const auto state = ProgressState();
        const bool active = g_galleryRules.Get(GallerySection::Pictures) != GalleryRule::Natural ||
                            g_galleryRules.Get(GallerySection::Movies) != GalleryRule::Natural;
        if (active && state.layout && state.inPlay && state.context && !state.cinematic && !state.movie && !state.transfer) {
            const auto snapshot = ReadGallery();
            for (size_t i = 0; i < snapshot.bases.size(); ++i) {
                if (snapshot.bases[i] != target) continue;
                const auto spec = ConditionAt(i);
                if (spec.section == GallerySection::Pictures ? snapshot.pictures : snapshot.movies) {
                    rule = g_galleryRules.Get(spec.section);
                } else {
                    g_galleryRules.Set(spec.section, GalleryRule::Natural);
                    g_status = "Gallery override cleared: condition/link schema changed.";
                    ProgressLog("gallery invalidated", g_status);
                }
                break;
            }
        }
    }
    ctx->gpr[3] = ConditionalEvent(target, event, rule,
        [&](uint32_t base) {
            ctx->gpr[3] = base;
            func_80045AC8(ctx);
            return ctx->gpr[3] != 0;
        },
        [&](uint32_t base) {
            ctx->gpr[3] = base;
            ctx->gpr[4] = Memory::Read32(base + 0x10);
            func_8001C1C4(ctx);
        },
        [&](uint32_t base, uint32_t result) {
            ctx->gpr[3] = ctx->gpr[4] = base;
            ctx->gpr[5] = result;
            func_80048B2C(ctx);
        });
}

bool Enabled() noexcept {
    static const bool enabled = RuntimeConfigFile::DevTools();
    return enabled;
}

bool ReimaginedOn() noexcept { return g_reimaginedStarted ? g_reimaginedOn : StartsReimagined(); }

void SetReimagined(bool on) noexcept {
    g_reimaginedStarted = true;
    g_reimaginedOn = on;
    aurora_set_reimagined(on ? 1 : 0);
}

int ReimaginedQuality() noexcept {
    return g_reimaginedStarted ? aurora_get_reimagined_quality() : RuntimeConfigFile::ReimaginedQuality();
}

void SetReimaginedQuality(int level) noexcept { aurora_set_reimagined_quality(level); }

void HandleSdlEvent(const SDL_Event& event, bool settingsOpen) noexcept {
    if (!Enabled()) return;
    if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && event.key.scancode == SDL_SCANCODE_F8) g_open = !g_open;
    if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && event.key.scancode == SDL_SCANCODE_F7) CycleCutoutMode();
    if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && event.key.scancode == SDL_SCANCODE_F3)
        no100f_recorder::Toggle();
    // LB opens and closes the menu like F8 (not mapped on the default controller layouts; it is L on the NSO GameCube
    // one). Not while F10 is open (LB/RB change its page) or with the Original Xbox layout (LB = soap bubble).
    if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && event.gbutton.button == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER &&
        !settingsOpen && !RuntimeConfigFile::XboxOriginalLayout()) {
        g_open = !g_open;
        g_focusOnOpen = g_open;
    }
}

uint16_t PressedButtons() noexcept {
    const uint16_t scripted = g_presses.empty() || g_pressFrames == 0 ? 0 : g_presses.front().buttons;
    return scripted | (g_skipPressed && SameSkipSequence() ? g_skipButtons : 0);
}

bool IsOpen() noexcept { return g_open; }

std::string WhereText() {
    Spot s;
    if (!ReadPlayer(s)) return "Player not found.";
    char b[128];
    std::snprintf(b, sizeof b, "%s %.3f %.3f %.3f yaw %.1f", Lower(IdString(s.scene)).c_str(), s.x, s.y, s.z,
                  s.yaw * 180.0f / 3.14159265f);
    return b;
}

bool BlocksInput() noexcept { return (g_open && g_focused) || g_cam.on; }

// RwCameraBeginUpdate replacement hook (see FreeCam): the main camera's frame gets the free camera pose.
namespace {
// Scooby's position the frame before (the campfire's rocks stop him from the side he came from).
struct CampfireStep {
    uint32_t scene = 0;
    bool known = false;
    float x = 0, z = 0;
};
CampfireStep g_campfireStep;
}  // namespace

// Reimagined's campfire (the light file's "fire", drawn by aurora: campfire_mesh in scene_stage.cpp). Its rocks ring the
// fire 1.3 sizes out and reach about 0.35 sizes either side and 0.45 sizes up; with Scooby's own radius they are a band
// he can't walk into: below their top he's put back on the side he came from (onto them from a jump: the nearer side).
// Inside, the logs' 0.68 sizes plus a little: the flames hurt him through the game's own hurt (0x8005A310, as a monster's
// touch; it ignores hits while he's still recovering from the last), up to just over the flame's height.
void UpdateCampfire(uint32_t camera, CpuContext* ctx) {
    constexpr float kScoobyRadius = 0.22f;
    const ReimaginedFire& fire = g_reimaginedFire;
    const uint32_t scene = CurrentScenePtr();
    if (scene != g_campfireStep.scene) g_campfireStep = {.scene = scene};
    if (camera != Read32Or0(kMainCameraPtr)) return;
    const uint32_t frame = Read32Or0(kPlayerFramePtr);
    if (!fire.on || aurora_get_reimagined() != 1 || !InPlay() || CutscenePlaying() || !Read32Or0(kPlayerControl) ||
        !IsGuestPtr(frame)) {
        g_campfireStep.known = false;
        return;
    }
    float x = ReadF(frame + 0x30), z = ReadF(frame + 0x38);
    const float y = ReadF(frame + 0x34);
    const float s = fire.size;
    const float reach = 0.35f * s + kScoobyRadius;
    const float inner = 1.3f * s - reach, outer = 1.3f * s + reach;
    float dx = x - fire.x, dz = z - fire.z;
    float d = std::sqrt(dx * dx + dz * dz);
    if (y < fire.y + 0.45f * s && d > inner && d < outer && d > 1e-4f) {
        bool inside = d - inner < outer - d;
        if (g_campfireStep.known) {
            const float px = g_campfireStep.x - fire.x, pz = g_campfireStep.z - fire.z;
            const float pd = std::sqrt(px * px + pz * pz);
            if (pd <= inner + 1e-3f) inside = true;
            else if (pd >= outer - 1e-3f) inside = false;
        }
        const float r = inside ? inner : outer;
        x = fire.x + dx / d * r;
        z = fire.z + dz / d * r;
        d = r;
        const uint32_t holder = Read32Or0(kPlayerModelPtr);
        const uint32_t model = IsGuestPtr(holder) ? Read32Or0(holder + 0x20) : 0;
        for (const uint32_t m : {frame, model}) {
            if (!IsGuestPtr(m)) continue;
            WriteF(m + 0x30, x);
            WriteF(m + 0x38, z);
        }
        WriteF(frame + 0x80, x);  // the previous position too, so the game's own step starts from here
        WriteF(frame + 0x88, z);
    }
    g_campfireStep = {.scene = scene, .known = true, .x = x, .z = z};
    if (d < 0.68f * s + 0.15f && y < fire.y + 1.1f * s) {
        CpuContext call = *ctx;
        CpuContextScope scope(&call);
        call.gpr[3] = 0;
        call.gpr[4] = 1;
        func_8005A310(&call);
    }
}

void ApplyFreecam(uint32_t camera, CpuContext* ctx) {
    if (!g_cam.on || camera != Read32Or0(kMainCameraPtr)) return;
    // A scene change (travel, a door, a warp) turns the free camera off: its pose belongs to the old scene.
    if (CurrentScenePtr() != g_camScene || CurrentSceneId() != g_camSceneId) {
        g_cam.on = false;
        ClearCamMotion();
        return;
    }
    const uint32_t frame = MainCameraFrame();
    if (!frame) return;
    float rows[4][3];
    CamRows(g_cam, rows);
    for (uint32_t r = 0; r < 4; ++r)
        for (uint32_t k = 0; k < 3; ++k) {
            WriteF(frame + 0x10 + r * 0x10 + k * 4, rows[r][k]);  // modelling
            WriteF(frame + 0x50 + r * 0x10 + k * 4, rows[r][k]);  // LTM
        }
    ctx->gpr[3] = frame;
    func_8016A300(ctx);  // RwFrameUpdateObjects: frame dirty -> view + frustum resynced
    ctx->gpr[3] = camera;
}

void Draw() noexcept {
#ifdef AURORA_HAS_SCENE_STAGE
    UpdateReimagined();  // every game, not only with the developer tools: the launcher's Reimagined option
#endif
    if (!Enabled() || !kReserved) return;
    ObserveGallery();
    if (InPlay() && CurrentSceneId() == kGalleryScene &&
        (g_galleryRules.Get(GallerySection::Pictures) != GalleryRule::Natural ||
         g_galleryRules.Get(GallerySection::Movies) != GalleryRule::Natural)) {
        const auto snapshot = ReadGallery();
        bool cleared = false;
        for (GallerySection section : {GallerySection::Pictures, GallerySection::Movies}) {
            if (!(section == GallerySection::Pictures ? snapshot.pictures : snapshot.movies) &&
                g_galleryRules.Get(section) != GalleryRule::Natural) {
                g_galleryRules.Set(section, GalleryRule::Natural);
                cleared = true;
            }
        }
        if (cleared) {
            g_status = "Gallery override cleared: missing/modified scene schema.";
            ProgressLog("gallery invalidated", g_status);
        }
    }
    UpdatePresses();
    const bool wasSkipping = g_skipRequest.Active();
    g_skipPressed = g_skipRequest.Press(SDL_GetTicks(), SameSkipSequence());
    if (wasSkipping && !g_skipRequest.Active())
        g_status = SameSkipSequence() ? "The game did not accept the skip within 10 seconds; retry when skippable."
                                      : "The cinematic sequence ended.";
    UpdatePending();
    ObservePlayerEdits();
    UpdateGod();
    UpdateMonsters();
    PollCommandFile();
    UpdateDrawn();
    UpdateTexLog();
    DrawFindToast();
    DrawCutoutToast();
    UpdateFreecam(g_open && g_focused);
    g_focused = false;
    if (!g_open) {
        g_focusOnOpen = false;
        return;
    }
    using OverlayTheme::Px;
    ImGui::SetNextWindowSize(ImVec2(Px(540.0f), Px(640.0f)), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImVec2(Px(30.0f), Px(40.0f)), ImGuiCond_FirstUseEver);
    // Opened with LB: expanded and focused (ImGui puts the nav cursor back on the last item)
    if (g_focusOnOpen) {
        ImGui::SetNextWindowCollapsed(false);
        ImGui::SetNextWindowFocus();
        g_focusOnOpen = false;
    }
    // NoNavFocus: ImGui's gamepad window switcher (X) would otherwise grab the menu while you play; LB opens it instead
    const bool visible = ImGui::Begin("Dev menu (F8)", &g_open, ImGuiWindowFlags_NoNavFocus);
    g_focused = g_open && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    if (visible) {
        // Header: the sign lettering of the F10 board, and the build this is.
        {
            using namespace OverlayTheme;
            ImDrawList* list = ImGui::GetWindowDrawList();
            const ImVec2 at = ImGui::GetCursorScreenPos();
            ImFont* heading = Heading();
            OutlinedText(list, heading, at, Col(Colour::Lime), Col(Colour::Ink), Px(2), "DEV MENU");
            const float width = heading->CalcTextSizeA(heading->FontSize, FLT_MAX, 0.0f, "DEV MENU").x;
            ImFont* small = Small();
            list->AddText(small, small->FontSize,
                          ImVec2(at.x + width + Px(12), at.y + heading->FontSize - small->FontSize - Px(1)),
                          Col(Colour::CreamDim), BuildInfo::Id());
            ImGui::Dummy(ImVec2(0.0f, heading->FontSize + Px(2)));
        }
        ImGui::TextDisabled(g_focused ? "Game input paused: click the game to move; LB or F8 closes the menu."
                                      : "Click here to use the menu; LB or F8 closes it.");
        ImGui::TextDisabled("Achievements are off while Developer tools is on; saves made now can't unlock them.");
        DrawStatus();
        ImGui::Separator();
        if (ImGui::BeginTabBar("devtabs", ImGuiTabBarFlags_FittingPolicyScroll)) {
            if (ImGui::BeginTabItem("Spots")) {
                DrawSpots();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Levels")) {
                DrawScenes();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Monsters")) {
                DrawMonsters();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Player")) {
                DrawPlayer();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Warps")) {
                DrawWarps();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Gallery")) {
                DrawGallery();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Diagnostics")) {
                DrawDiagnostics();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Resources")) {
                no100f_resources::Draw();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Textures")) {
                DrawTextures();
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
    }
    ImGui::End();
}

} // namespace no100f_devmenu

extern "C" void No100f_DevmenuConditionalEvent(CpuContext* ctx) {
    no100f_devmenu::GalleryConditionalCallback(ctx);
}
PPC_NATIVE_OVERRIDE_VOID(80045A3C, No100f_DevmenuConditionalEvent, (CpuContext* ctx), (ctx));

// RwCameraBeginUpdate (0x80168C78) is `return camera->beginUpdate(camera)` (+0x18); native in full so the free camera
// can replace the main camera's frame first.
extern "C" void No100f_DevmenuCameraBeginUpdate(CpuContext* ctx) {
    const uint32_t camera = ctx->gpr[3];
    no100f_devmenu::UpdateCampfire(camera, ctx);
    no100f_devmenu::ApplyFreecam(camera, ctx);
    InvokeIndirectCpu(Memory::Read32(camera + 0x18), ctx);
}
PPC_NATIVE_OVERRIDE_VOID(80168C78, No100f_DevmenuCameraBeginUpdate, (CpuContext* ctx), (ctx));
