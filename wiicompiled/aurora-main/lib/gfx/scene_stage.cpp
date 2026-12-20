#include "scene_stage.hpp"

#include "bloom.hpp"
#include "png_io.hpp"
#include "texture_replacement.hpp"
#include "../gx/gx.hpp"
#include "../internal.hpp"
#include "tracy/Tracy.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <optional>
#include <string>
#include <mutex>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace aurora::gfx::scene_stage {
namespace {
using webgpu::g_device;
using webgpu::g_queue;
Module Log("aurora::gfx::scene_stage");

// ----- Tuning (world units are the game's; Scooby is about 1.3 tall)
// How far around a surface other surfaces darken it.
constexpr float kAoRadius = 0.5f;
// How dark a fully crowded spot gets (before the strength setting).
constexpr float kAoIntensity = 0.9f;
// Ignores occluders this close to the surface's own plane, per unit of distance from the camera (flat surfaces must
// not shade themselves through depth-buffer precision).
constexpr float kAoBias = 0.002f;
// Ignores occluders less than about this steep above the surface (sine of the angle): the game's low-poly rocks and
// walls meet at shallow angles, which would otherwise darken every polygon edge.
constexpr float kAoAngleBias = 0.26f;
// The occlusion fades out between these distances from the camera: far away it is small and noisy.
constexpr float kAoFadeStart = 40.f;
constexpr float kAoFadeEnd = 80.f;
// And it fades in between these: things right in front of the camera (tree trunks, posts the camera passes) cover
// much of the picture, and their shading came out blotchy; Scooby is about 4 units away.
constexpr float kAoNearFadeStart = 1.f;
constexpr float kAoNearFadeEnd = 2.5f;
// The longest sampling radius, as a share of the picture's height (close up, the radius covers a lot of screen).
constexpr float kAoMaxRadiusOfHeight = 0.05f;
// Cartoon ink outlines: line width as a share of the picture's height per level (Thin, Bold), how dark the ink is,
// and the distances over which the lines fade out (far away they would crowd into clutter).
constexpr float kInkWidthOfHeight[] = {1.f / 540.f, 1.f / 320.f};
constexpr float kInkDarkness[] = {0.85f, 0.9f};
constexpr float kInkFadeStart = 35.f;
constexpr float kInkFadeEnd = 80.f;
// The depth view's distance scale: a surface this far from the camera shows at 1/e brightness.
constexpr float kDepthViewDistance = 8.f;

std::atomic_int g_viewMode{0};
std::unordered_set<HashType> g_solidSurfaces;
std::atomic<float> g_aoStrength{0.f};
std::atomic_int g_inkLevel{0};
Camera g_camera;

// ----- Relighting experiment (NO100F_RELIGHT=<file>). The file, one item per line ('#' comments), world space:
//   ambient R G B
//   moon DX DY DZ R G B          (direction toward the moon)
//   light X Y Z RADIUS R G B
//   scale RADIUS_SCALE POINT_INTENSITY
//   far NEAR FAR                 (the light fades out from NEAR to FAR units away: distant backdrops stay as painted)
//   shadow RADIUS SIZE BIAS      (moon shadows within RADIUS units round the view, SIZE texels; RADIUS 0 = none)
//   moonshadow STRENGTH          (how dark the moon's shadows are: 1 = all its light blocked, 0 = none)
//   lampshadow COUNT [SIZE [BIAS]] (the COUNT (up to 4, 0 = none) lamps nearest the view cast shadows, each from a
//                                 depth map of SIZE texels looking down from its globe; BIAS in units)
//   unlit KEY                    (a texture drawn as the game draws it: the sky band, painted backdrops)
//   hide KEY                     (a texture not drawn at all: the game's painted shadow decals)
//   opaque KEY                   (a texture drawn solid, never blended: trees the game fades near the camera)
//   glass KEY                    (a texture with clear glass: its pale texels (lowest channel over 0.79) see-through,
//                                 drawn blended after the solid scene; the hint pickups' magnifying-glass lens)
//   fuzz KEY HEIGHT [LAYERS] [green]  (a texture whose surfaces grow short grass: its draws again LAYERS times (default
//                                 12, at most 32), each lifted a step higher up to HEIGHT units along the model's up,
//                                 keeping only thin blade tips on a grid fixed to the ground; thins out with distance.
//                                 "green": blades only where the texture is green (a path tile's gravel stays bare); not
//                                 for a plain lawn, whose olive texels sit near the cut so its mipmaps would change how
//                                 many blades grow at set distances: lines across the lawn that move with the camera)
//   emissive KEY STRENGTH [HALO [R G B]] (a texture that glows: lit as usual, then STRENGTH (0..1) of its own colour
//                                 added; with HALO (0..1), that share also makes a thin halo round it (needs the bloom
//                                 on); with R G B (0..1), both glow in that colour at the texture's brightness)
//   warmglow KEY                 (an emissive texture glows only from its warm texels (red well above blue): a lit
//                                 window's glass, not its frame)
//   spin KEY                    (models with this texture turned about their own up axis by an angle from where they
//                                 stand: pickups the game spins in step start at different angles)
//   deblue S                     (0..1: how much blue the original textures lose under the new light)
//   fire X Y Z [SIZE [INTENSITY]] (a campfire on the ground there: flickering light, flame, embers, logs; SIZE = the
//                                 scorched patch's radius, default 0.6)
//   firemask 0|1                 (the flame's core into the depth buffer, default 1)
//   beacon X Y Z [PERIOD [LENGTH [R G B]]] (a lighthouse's lamp at X Y Z: a beam of light turning round it once every
//                                 PERIOD seconds (default 6; negative turns the other way), seen in the air for LENGTH
//                                 units (default 60) and lighting what it sweeps over farther, past the "far" fade too;
//                                 a warm light in the lamp room and a flare when the beam faces the camera; colour
//                                 default 1 0.88 0.62)
//   lamp X GROUND_Y Z            (a mercury-vapour post-top lamp standing there; its light in its globe)
//   lampcolor R G B [RADIUS]     (every lamp's light; default 0.5 0.85 1.0, radius 5)
//   lampheight H                 (every lamp's height, ground to finial tip; default 4.1: the pole stretches)
//   walllamp X Y Z YAW           (a wall lantern: the post-top's globe at half size on an iron bracket; X Y Z on the
//                                 wall, at the globe's light; YAW: the way it faces, degrees, 0 = +z, 90 = +x; its
//                                 light is the lamps' colour, 0.6 of their radius, with no shadow map of its own)
//   lantern X Y Z YAW [SIZE [REACH [DROP [SWING]]]] (a hanging carriage lantern, warm: X Y Z the middle of its glass;
//                                 SIZE scales it (1: 0.3 wide glass); DROP: the chain above its roof; REACH > 0: an iron
//                                 arm from a wall REACH behind it (YAW: the way the arm points out, degrees, 0 = +z),
//                                 with a backplate and brace; 0: the chain ends in a ring (hung from something there);
//                                 SWING: degrees it sways across the arm in the breeze (half that along it), 0 = still)
//   boxlantern X Y Z YAW [SIZE [DROP [SWING]]] (a hanging box lantern, warm: square glass in a wire guard on a tapered
//                                 font, a wide pagoda roof; X Y Z the middle of its glass, 0.91 tall at SIZE 1 (the ring
//                                 on top at Y + 0.43 x SIZE); hung by DROP of chain from a ring; YAW turns its faces)
//   pathlantern X GROUND_Y Z [YAW] (a short post with an octagonal lantern on top, warm, 0.95 tall)
//   lanterncolor R G B [RADIUS]  (both lanterns' light; default 1 0.7 0.35, radius 4.5 (a size 2.5 lantern; a
//                                 smaller one less, a path lantern half); no shadow maps of their own)
//   mountains LOW_DEG HIGH_DEG R G B (ridges round the sky's horizon between those heights; colour of the nearest)
//   mountains 0                     (no ridges: a level whose own scenery closes the horizon)
//   model FILE X Y Z YAW [SCALE] (a mesh from FILE, beside the light file: "v x y z [r g b]" and "f a b c ..." lines,
//                                 y up, facing +z, its origin at its foot; stood at X Y Z, turned YAW degrees (0 = +z,
//                                 90 = +x), scaled; drawn and lit like the other props, its vertices' colours as its
//                                 own; casts moon and lamp shadows. With `hide` on the old model's texture, it
//                                 replaces a model of the game's. Optionally textured: "texture PNG" (beside the
//                                 file), "vt u v" lines (the picture's own coordinates, v down, repeating) and faces
//                                 "f a/ta b/tb c/tc": the picture times the vertex colours, its alpha below 0.5 cut out)
//   move ID X Y Z [YAW]         (read by the runtime: an entity moved there, no100f_devmenu.cpp)
//   shift ID DX DY DZ            (read by the runtime: a trigger moved by an offset)
// Each level's file is reimagined/<level>.txt beside the game, read after common.txt beside it (what every level
// shares; a level's own lines add to it or override it); all of Reimagined: .agents/reimagined.md.
//   sky ZR ZG ZB HR HG HB        (a night sky behind everything: zenith and horizon colours; hide the game's band)
//   moondisc RADIUS_DEG R G B    (the moon drawn in the sky at the moon's direction; radius 0 = none)
//   moontex KEY                  (the moon's picture: a texture name, looked up like the game's, so a pack can
//                                 replace it; the disc's colour multiplies it; none or missing: a drawn disc)
//   stars DENSITY                (0 to about 0.1)
constexpr size_t kMaxRelightLights = 32;
// A beacon's beam ("beacon"): its radius at the lamp, how much wider it gets per unit out, how strongly it lights what
// it falls on and how bright it shows in the air; and the radius of the light in its lamp room.
constexpr float kBeaconRadius = 0.45f;
constexpr float kBeaconSpread = 0.11f;
constexpr float kBeaconSurface = 1.2f;
constexpr float kBeaconAir = 0.55f;
constexpr float kBeaconLampRadius = 7.f;
// A Reimagined lamp at its default height: the fluted pole between kLampPoleBottom and kLampPoleTop, the globe (drawn by
// push_lamp_globe) and its light, inside the globe about where it is widest, all above its ground; the finial's tip at
// kLampHeight. "lampheight H" stretches the pole only: everything above it rises by H - kLampHeight.
constexpr float kLampPoleBottom = 0.48f;
constexpr float kLampPoleTop = 2.98f;
constexpr float kLampGlobeBottom = 3.18f;
constexpr float kLampGlobeTop = 3.92f;
constexpr float kLampHeight = kLampGlobeTop + 0.18f;
constexpr float kLampLightHeight = 3.5f;
static_assert(kLampGlobeBottom < kLampLightHeight && kLampLightHeight < kLampGlobeTop, "a lamp's light is in its globe");
// A wall lantern ("walllamp"), from its point on the wall: the globe kWallGlobeScale of a post-top's, its axis
// kWallReach out from the wall, its bottom kWallGlobeBottom below the point (so the light, at the point's height, is
// about where the globe is widest).
constexpr float kWallGlobeScale = 0.5f;
constexpr float kWallReach = 0.24f;
constexpr float kWallGlobeBottom = -0.15f;
constexpr float kWallLightRadius = 0.6f;  // of the lamps' radius
// A path lantern ("pathlantern"), from its ground: the post up to kPathLanternGlassBottom, the glass to
// kPathLanternGlassTop, its light between.
constexpr float kPathLanternGlassBottom = 0.62f;
constexpr float kPathLanternGlassTop = 0.82f;
constexpr float kPathLanternLight = 0.72f;
struct RelightLight {
  float pos[3];
  float radius;
  float color[3];
  bool shadow = false;  // casts shadows from the solid scene's depth (the lamps' lights)
  int lantern = -1;     // a swinging lantern's light: its index in `lanterns`, moved with the glass each frame
};
// A "model" file's vertex, in the model's own space (y up, its foot at the origin): colour, and for a textured model
// its picture's coordinates and layer (-1: none).
struct ModelVertex {
  float pos[3];
  float color[3];
  float uv[2];
  float layer;
};
// One model file, read once however often it is placed: its vertices in RelightScene::modelVertices and its
// triangles in modelIndices (three each, counted from its first vertex), the ball round them (for leaving out what a
// pass can't see) and how tall it is (the sway grows with the height).
struct ModelMesh {
  std::string file;
  uint32_t firstVertex = 0;
  uint32_t first = 0, count = 0;  // indices
  float centre[3] = {};
  float radius = 0.f;
  float top = 0.f;
};
// One "model" line: a mesh stood in the world. The vertex shaders place it (ModelPlace), so a mesh's triangles are
// stored once, not once per place.
struct ModelInstance {
  uint32_t mesh = 0;
  float pos[3] = {};
  float cosYaw = 1.f, sinYaw = 0.f, scale = 1.f;
  float sway = 0.f, phase = 0.f, speed = 0.f;  // how far its top moves (0: still), its phase and angular speed
  float centre[3] = {};                         // the mesh's ball in the world (the sway added to its radius)
  float radius = 0.f;
};
// A swaying model's default period ("model ... SCALE SWAY [PERIOD]"), seconds.
constexpr float kModelSwayPeriod = 3.6f;
// The models' pictures, all resampled to one size (they are the layers of one texture array).
constexpr uint32_t kModelTextureSize = 512;
struct ModelTexture {
  std::string path;
  std::vector<uint8_t> rgba;  // kModelTextureSize squared, RGBA8
};
struct RelightScene {
  bool loaded = false;
  float ambient[3] = {0.3f, 0.3f, 0.35f};
  bool hasMoon = false;
  float moonDir[3] = {0.f, 1.f, 0.f};
  float moonColor[3] = {0.5f, 0.55f, 0.7f};
  float radiusScale = 1.f;
  float pointIntensity = 1.f;
  float deblue = 0.f;
  bool hasFire = false;
  float firePos[3] = {};
  float fireSize = 0.6f;
  bool fireMask = true;  // "firemask 0": no flame core in the depth buffer (for comparing)
  float fireIntensity = 1.f;
  bool hasBeacon = false;  // "beacon X Y Z [PERIOD [LENGTH [R G B]]]"
  float beaconPos[3] = {};
  float beaconPeriod = 6.f;
  float beaconLength = 60.f;
  float beaconColor[3] = {1.f, 0.88f, 0.62f};
  bool hasMountains = false;
  float mountainLow = 2.f, mountainHigh = 7.f;
  float mountainColor[3] = {0.03f, 0.07f, 0.08f};  // "deblue S": 0..1, how much of the original textures' blue (positive Cb) goes
  float fadeNear = 1e6f, fadeFar = 2e6f;
  float shadowRadius = 40.f;
  uint32_t shadowSize = 2048;
  float shadowBias = 0.15f;  // units toward the moon
  std::vector<RelightLight> lights;
  std::unordered_set<std::string> unlit;
  std::unordered_set<std::string> hidden;
  std::unordered_set<std::string> opaque;
  std::unordered_set<std::string> glass;  // "glass KEY"
  struct Fuzz {
    float height;
    int layers;
    bool green;
  };
  std::unordered_map<std::string, Fuzz> fuzz;  // "fuzz KEY HEIGHT [LAYERS] [green]"
  float fuzzLayers = 1.f;  // "fuzzlayers SCALE": every fuzz's layer count times this (0: no shell grass)
  std::unordered_map<std::string, std::array<float, 5>> emissive;  // "emissive KEY STRENGTH [HALO [R G B]]"
  std::unordered_set<std::string> warmGlow;                        // "warmglow KEY"
  std::unordered_set<std::string> spin;
  std::vector<std::array<float, 3>> lamps;    // "lamp X GROUND_Y Z"
  float lampColor[3] = {0.5f, 0.85f, 1.f};   // "lampcolor R G B [RADIUS]": the light each lamp adds at its globe
  float lampRadius = 5.f;
  float lampRise = 0.f;  // "lampheight H": H - kLampHeight, how far the pole is stretched
  std::vector<std::array<float, 4>> wallLamps;  // "walllamp X Y Z YAW" (YAW in radians here)
  // "lantern X Y Z YAW SIZE REACH DROP SWING" and "boxlantern" (YAW and SWING in radians), then the style (kLanternStyle)
  std::vector<std::array<float, 9>> lanterns;
  std::vector<std::array<float, 4>> pathLanterns;  // "pathlantern X GROUND_Y Z YAW" (YAW in radians)
  std::vector<ModelVertex> modelVertices;    // "model": each model file's vertices, in its own space
  std::vector<uint32_t> modelIndices;        // and its triangles (ModelMesh)
  std::vector<ModelMesh> modelMeshes;        // the files, in the order first named
  std::vector<ModelInstance> modelInstances;  // the "model" lines, sorted by mesh (finish_models)
  int quality = 2;                            // the quality it was read at (0 low, 1 medium, 2 high)
  std::vector<ModelTexture> modelTextures;  // their pictures ("texture" in a model file), by layer
  float lanternColor[3] = {1.f, 0.7f, 0.35f};
  float lanternRadius = 4.5f;
  float moonShadowStrength = 1.f;
  uint32_t lampShadowCount = kMaxLampShadows;
  uint32_t lampShadowSize = 1024;
  float lampShadowBias = 0.05f;
  bool hasSky = false;
  float skyZenith[3] = {0.02f, 0.035f, 0.07f};
  float skyHorizon[3] = {0.08f, 0.2f, 0.19f};
  float moonRadiusDeg = 2.0f;
  float moonDisc[3] = {0.93f, 0.93f, 0.86f};
  std::string moonTexture;
  float starDensity = 0.035f;
};

// The light file: the one set_relight_file gave (the runtime: this level's), else NO100F_REIMAGINED / NO100F_RELIGHT.
std::mutex g_relightPathMutex;
std::string g_relightPath;
bool g_relightPathSet = false;

std::string chosen_relight_path() {
    std::string chosen;
    std::lock_guard lock(g_relightPathMutex);
    if (g_relightPathSet) return g_relightPath;
    const char* env = std::getenv("NO100F_REIMAGINED");
    if (env == nullptr || *env == '\0') env = std::getenv("NO100F_RELIGHT");
    if (env != nullptr) chosen = env;
    return chosen;
}

// The shared light file beside a level's: read first, so a level's file only adds what is its own (and can override
// the shared settings). None for the shared file itself, or when there isn't one.
std::string shared_relight_path(const std::string& chosen) {
    std::error_code ec;
    const std::filesystem::path level(chosen);
    const auto shared = level.parent_path() / "common.txt";
    if (level.filename() == "common.txt" || !std::filesystem::is_regular_file(shared, ec)) return {};
    return shared.string();
}

// A model's picture: its layer in `textures`, loaded (and resampled to kModelTextureSize) the first time a model names
// it. -1 when it can't be read.
int model_texture_layer(const std::filesystem::path& png, std::vector<ModelTexture>& textures) {
    const std::string key = png.lexically_normal().string();
    for (size_t i = 0; i < textures.size(); ++i)
      if (textures[i].path == key) return static_cast<int>(i);
    const auto image = png::load_png_file(png);
    if (!image || image->width == 0 || image->height == 0) {
      Log.warn("Reimagined: can't read model texture {}", key);
      return -1;
    }
    ModelTexture tex{.path = key};
    tex.rgba.resize(size_t{kModelTextureSize} * kModelTextureSize * 4);
    const uint8_t* src = image->data.data();
    for (uint32_t y = 0; y < kModelTextureSize; ++y)
      for (uint32_t x = 0; x < kModelTextureSize; ++x) {
        const uint32_t sx = x * image->width / kModelTextureSize, sy = y * image->height / kModelTextureSize;
        std::memcpy(&tex.rgba[(size_t{y} * kModelTextureSize + x) * 4], src + (size_t{sy} * image->width + sx) * 4, 4);
      }
    textures.push_back(std::move(tex));
    return static_cast<int>(textures.size()) - 1;
}

// A model file's triangles into the scene (ModelMesh), in the model's own space with their vertices' colours, and its
// picture's coordinates when it names one ("texture PNG", "vt u v", faces "a/ta ..."). Polygons are split into fans; a
// face naming a vertex that isn't there is left out. The mesh's index, or -1 when the file can't be read.
int load_model_mesh(const std::filesystem::path& file, RelightScene& s) {
    const std::string name = file.lexically_normal().string();
    for (size_t i = 0; i < s.modelMeshes.size(); ++i)
      if (s.modelMeshes[i].file == name) return static_cast<int>(i);
    FILE* f = std::fopen(name.c_str(), "r");
    if (f == nullptr) {
      Log.warn("Reimagined: can't open model {}", name);
      return -1;
    }
    auto& out = s.modelVertices;
    std::vector<ModelVertex> verts;
    std::vector<std::array<float, 2>> uvs;
    int layer = -1;
    const size_t before = out.size(), firstIndex = s.modelIndices.size();
    // A corner (the file's vertex and picture coordinates) is stored once and shared by the triangles that use it:
    // a tree's vertex is in five or six of them.
    std::unordered_map<uint64_t, uint32_t> stored;
    char line[512];
    while (std::fgets(line, sizeof line, f) != nullptr) {
      if (line[0] == 'v' && line[1] == ' ') {
        float v[6] = {0.f, 0.f, 0.f, 0.7f, 0.7f, 0.7f};
        std::sscanf(line + 2, "%f %f %f %f %f %f", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]);
        verts.push_back({{v[0], v[1], v[2]}, {v[3], v[4], v[5]}, {}, -1.f});
      } else if (line[0] == 'v' && line[1] == 't' && line[2] == ' ') {
        std::array<float, 2> uv{};
        std::sscanf(line + 3, "%f %f", &uv[0], &uv[1]);
        uvs.push_back(uv);
      } else if (std::strncmp(line, "texture ", 8) == 0) {
        char picture[256] = {};
        if (std::sscanf(line + 8, "%255s", picture) == 1)
          layer = model_texture_layer(file.parent_path() / picture, s.modelTextures);
      } else if (line[0] == 'f' && line[1] == ' ') {
        long idx[32], tex[32];
        int count = 0;
        for (char* p = line + 2; count < 32;) {
          char* end = nullptr;
          const long i = std::strtol(p, &end, 10);
          if (end == p) break;
          idx[count] = i < 0 ? static_cast<long>(verts.size()) + i : i - 1;  // "a/b/c": the position's index
          tex[count] = -1;
          p = end;
          if (*p == '/' && p[1] != '/') {  // then the picture coordinates' index
            const long ti = std::strtol(p + 1, &end, 10);
            if (end != p + 1) tex[count] = ti < 0 ? static_cast<long>(uvs.size()) + ti : ti - 1;
          }
          ++count;
          while (*p != '\0' && *p != ' ' && *p != '\t') ++p;
        }
        const auto valid = [&](long i) { return i >= 0 && static_cast<size_t>(i) < verts.size(); };
        const auto corner = [&](int k) {
          const bool textured = layer >= 0 && tex[k] >= 0 && static_cast<size_t>(tex[k]) < uvs.size();
          const uint64_t key = (static_cast<uint64_t>(idx[k]) << 32) | (textured ? static_cast<uint32_t>(tex[k]) + 1 : 0);
          const auto [it, added] = stored.try_emplace(key, static_cast<uint32_t>(out.size() - before));
          if (added) {
            ModelVertex v = verts[idx[k]];
            if (textured) {
              v.uv[0] = uvs[tex[k]][0];
              v.uv[1] = uvs[tex[k]][1];
              v.layer = static_cast<float>(layer);
            }
            out.push_back(v);
          }
          return it->second;
        };
        for (int j = 2; j < count; ++j)
          if (valid(idx[0]) && valid(idx[j - 1]) && valid(idx[j]))
            for (const int k : {0, j - 1, j}) s.modelIndices.push_back(corner(k));
      }
    }
    std::fclose(f);
    ModelMesh mesh{.file = name,
                   .firstVertex = static_cast<uint32_t>(before),
                   .first = static_cast<uint32_t>(firstIndex),
                   .count = static_cast<uint32_t>(s.modelIndices.size() - firstIndex)};
    if (mesh.count > 0) {
      float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
      for (size_t i = before; i < out.size(); ++i)
        for (int k = 0; k < 3; ++k) {
          lo[k] = std::min(lo[k], out[i].pos[k]);
          hi[k] = std::max(hi[k], out[i].pos[k]);
        }
      for (int k = 0; k < 3; ++k) mesh.centre[k] = 0.5f * (lo[k] + hi[k]);
      for (size_t i = before; i < out.size(); ++i) {
        const float d[3] = {out[i].pos[0] - mesh.centre[0], out[i].pos[1] - mesh.centre[1],
                            out[i].pos[2] - mesh.centre[2]};
        mesh.radius = std::max(mesh.radius, std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
      }
      mesh.top = std::max(hi[1], 0.f);
    }
    Log.info("Reimagined: model {}: {} triangles, {} vertices{}", name, mesh.count / 3, out.size() - before,
             layer >= 0 ? " (textured)" : "");
    s.modelMeshes.push_back(std::move(mesh));
    return static_cast<int>(s.modelMeshes.size()) - 1;
}

// "model FILE X Y Z YAW [SCALE [SWAY [PERIOD]]]": the file's mesh stood in the scene (t: X Y Z YAW SCALE SWAY PERIOD,
// YAW in degrees). With SWAY, the model sways in the wind: its top moves up to SWAY units, lower parts less (with the
// square of their height), over PERIOD seconds. Below high quality a file with a lighter sibling uses that
// (cypress.obj -> cypress_lite.obj). False when the file can't be read.
bool load_model(std::filesystem::path file, const float t[7], RelightScene& s) {
    if (s.quality < 2) {
      auto lite = file;
      lite.replace_filename(file.stem().string() + "_lite" + file.extension().string());
      std::error_code ec;
      if (std::filesystem::exists(lite, ec)) file = lite;
    }
    const int mesh = load_model_mesh(file, s);
    if (mesh < 0) return false;
    const auto& m = s.modelMeshes[mesh];
    if (m.count == 0) return true;
    const float yaw = t[3] * 3.14159265f / 180.f, c = std::cos(yaw), sn = std::sin(yaw);
    ModelInstance in{.mesh = static_cast<uint32_t>(mesh),
                     .pos = {t[0], t[1], t[2]},
                     .cosYaw = c,
                     .sinYaw = sn,
                     .scale = t[4] > 0.f ? t[4] : 1.f};
    if (t[5] > 0.f && m.top > 0.f) {
      in.sway = t[5];
      // a phase from where it stands, so neighbours don't sway in step
      in.phase = std::fmod(std::abs(std::sin(t[0] * 12.9898f + t[2] * 78.233f) * 43758.5453f), 6.2831853f);
      in.speed = 6.2831853f / (t[6] > 0.1f ? t[6] : kModelSwayPeriod);
    }
    const float x = m.centre[0] * in.scale, y = m.centre[1] * in.scale, z = m.centre[2] * in.scale;
    in.centre[0] = t[0] + x * c + z * sn;
    in.centre[1] = t[1] + y;
    in.centre[2] = t[2] - x * sn + z * c;
    in.radius = m.radius * in.scale + in.sway * 1.2f;
    s.modelInstances.push_back(in);
    return true;
}

// The models once every line is read: sorted by mesh, so each mesh's places are next to each other (one draw each).
void finish_models(RelightScene& s) {
    if (s.modelInstances.empty()) return;
    std::stable_sort(s.modelInstances.begin(), s.modelInstances.end(),
                     [](const ModelInstance& a, const ModelInstance& b) { return a.mesh < b.mesh; });
    size_t placed = 0;
    for (const auto& in : s.modelInstances) placed += s.modelMeshes[in.mesh].count / 3;
    Log.info("Reimagined: {} models placed from {} files: {} triangles stored, {} placed", s.modelInstances.size(),
             s.modelMeshes.size(), s.modelIndices.size() / 3, placed);
}

// One light file's lines into `s`, on top of what is there. False when it can't be opened.
// "quality LEVELS" says which quality levels the lines after it are for, up to the next such line or the file's end:
// low, medium or high, with + for "and higher" or - for "and lower" (quality medium+), or all. Lines for other levels
// than the scene's (RelightScene::quality) are skipped.
bool read_relight_file(const char* path, RelightScene& s) {
    FILE* f = std::fopen(path, "r");
    if (f == nullptr) {
      Log.warn("Relight: can't open {}", path);
      return false;
    }
    int lowest = 0, highest = 2;  // the levels the current lines are for
    char line[256];
    while (std::fgets(line, sizeof line, f) != nullptr) {
      char word[16] = {};
      float v[8] = {};
      const int n = std::sscanf(line, "%15s %f %f %f %f %f %f %f %f", word, &v[0], &v[1], &v[2], &v[3], &v[4], &v[5],
                                &v[6], &v[7]);
      if (n < 1 || word[0] == '#') continue;
      const std::string_view w(word);
      char key[128] = {};
      if (w == "quality") {
        lowest = 0, highest = 2;
        if (std::sscanf(line, "%15s %127s", word, key) == 2) {
          std::string_view levels(key);
          const char mark = levels.empty() ? '\0' : levels.back();
          if (mark == '+' || mark == '-') levels.remove_suffix(1);
          const int level = levels == "low" ? 0 : levels == "medium" ? 1 : levels == "high" ? 2 : -1;
          if (level >= 0) {
            lowest = mark == '-' ? 0 : level;
            highest = mark == '+' ? 2 : level;
          } else if (levels != "all") {
            Log.warn("Reimagined: unknown quality '{}' in {}", key, path);
          }
        }
        continue;
      }
      if (s.quality < lowest || s.quality > highest) continue;
      if (w == "unlit" && std::sscanf(line, "%15s %127s", word, key) == 2) {
        s.unlit.emplace(key);
        continue;
      }
      if (w == "hide" && std::sscanf(line, "%15s %127s", word, key) == 2) {
        s.hidden.emplace(key);
        continue;
      }
      if (w == "warmglow" && std::sscanf(line, "%15s %127s", word, key) == 2) {
        s.warmGlow.emplace(key);
        continue;
      }
      float model[7] = {0.f, 0.f, 0.f, 0.f, 1.f, 0.f, kModelSwayPeriod};
      if (w == "model" && std::sscanf(line, "%15s %127s %f %f %f %f %f %f %f", word, key, &model[0], &model[1],
                                      &model[2], &model[3], &model[4], &model[5], &model[6]) >= 6) {
        load_model(std::filesystem::path(path).parent_path() / key, model, s);
        continue;
      }
      float strength = 0.f;
      float halo = 0.f;
      float tint[3] = {0.f, 0.f, 0.f};
      if (w == "emissive" && std::sscanf(line, "%15s %127s %f %f %f %f %f", word, key, &strength, &halo, &tint[0],
                                         &tint[1], &tint[2]) >= 3) {
        s.emissive[key] = {std::clamp(strength, 0.f, 1.f), std::clamp(halo, 0.f, 1.f), std::clamp(tint[0], 0.f, 1.f),
                           std::clamp(tint[1], 0.f, 1.f), std::clamp(tint[2], 0.f, 1.f)};
        continue;
      }
      if (w == "moontex" && std::sscanf(line, "%15s %127s", word, key) == 2) {
        s.moonTexture = key;
        continue;
      }
      if (w == "spin" && std::sscanf(line, "%15s %127s", word, key) == 2) {
        s.spin.emplace(key);
      } else if (w == "opaque" && std::sscanf(line, "%15s %127s", word, key) == 2) {
        s.opaque.emplace(key);
        continue;
      } else if (w == "glass" && std::sscanf(line, "%15s %127s", word, key) == 2) {
        s.glass.emplace(key);
        continue;
      } else if (w == "fuzz") {
        float height = 0.f;
        int layers = 12;
        char flag[16] = {};
        if (std::sscanf(line, "%15s %127s %f %d %15s", word, key, &height, &layers, flag) >= 3 && height > 0.f)
          s.fuzz[key] = {std::clamp(height, 0.01f, 2.5f), std::clamp(layers, 2, 32), std::string_view(flag) == "green"};
        continue;
      }
      if (w == "ambient" && n >= 4) {
        std::copy(v, v + 3, s.ambient);
      } else if (w == "moon" && n >= 7) {
        const float len = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        if (len > 0.f) {
          for (int i = 0; i < 3; ++i) s.moonDir[i] = v[i] / len;
          std::copy(v + 3, v + 6, s.moonColor);
          s.hasMoon = true;
        }
      } else if (w == "light" && n >= 8 && s.lights.size() < kMaxRelightLights) {
        s.lights.push_back({{v[0], v[1], v[2]}, v[3], {v[4], v[5], v[6]}});
      } else if (w == "fire" && n >= 4) {
        s.hasFire = true;
        std::copy(v, v + 3, s.firePos);
        if (n >= 5) s.fireSize = std::max(v[3], 0.05f);
        if (n >= 6) s.fireIntensity = std::max(v[4], 0.f);
      } else if (w == "beacon" && n >= 4) {
        s.hasBeacon = true;
        std::copy(v, v + 3, s.beaconPos);
        if (n >= 5 && std::abs(v[3]) > 0.1f) s.beaconPeriod = v[3];
        if (n >= 6) s.beaconLength = std::max(v[4], 1.f);
        if (n >= 9) std::copy(v + 5, v + 8, s.beaconColor);
      } else if (w == "lamp" && n >= 4) {
        s.lamps.push_back({v[0], v[1], v[2]});
      } else if (w == "walllamp" && n >= 5) {
        s.wallLamps.push_back({v[0], v[1], v[2], v[3] * 3.14159265f / 180.f});
      } else if (w == "lantern" && n >= 5) {
        constexpr float kRad = 3.14159265f / 180.f;
        s.lanterns.push_back({v[0], v[1], v[2], v[3] * kRad, n >= 6 ? std::max(v[4], 0.1f) : 1.f,
                              n >= 7 ? std::max(v[5], 0.f) : 0.f, n >= 8 ? std::max(v[6], 0.f) : 0.f,
                              n >= 9 ? std::clamp(v[7], 0.f, 30.f) * kRad : 0.f, 0.f});
      } else if (w == "boxlantern" && n >= 5) {
        constexpr float kRad = 3.14159265f / 180.f;
        s.lanterns.push_back({v[0], v[1], v[2], v[3] * kRad, n >= 6 ? std::max(v[4], 0.1f) : 1.f, 0.f,
                              n >= 7 ? std::max(v[5], 0.f) : 0.f, n >= 8 ? std::clamp(v[6], 0.f, 30.f) * kRad : 0.f,
                              1.f});
      } else if (w == "pathlantern" && n >= 4) {
        s.pathLanterns.push_back({v[0], v[1], v[2], n >= 5 ? v[3] * 3.14159265f / 180.f : 0.f});
      } else if (w == "lanterncolor" && n >= 4) {
        std::copy(v, v + 3, s.lanternColor);
        if (n >= 5) s.lanternRadius = std::max(v[3], 0.f);
      } else if (w == "moonshadow" && n >= 2) {
        s.moonShadowStrength = std::clamp(v[0], 0.f, 1.f);
      } else if (w == "fuzzlayers" && n >= 2) {
        s.fuzzLayers = std::clamp(v[0], 0.f, 2.f);
      } else if (w == "lampshadow" && n >= 2) {
        s.lampShadowCount = static_cast<uint32_t>(std::clamp(v[0], 0.f, static_cast<float>(kMaxLampShadows)));
        if (n >= 3) s.lampShadowSize = static_cast<uint32_t>(std::clamp(v[1], 128.f, 4096.f));
        if (n >= 4) s.lampShadowBias = std::max(v[2], 0.f);
      } else if (w == "lampcolor" && n >= 4) {
        std::copy(v, v + 3, s.lampColor);
        if (n >= 5) s.lampRadius = std::max(v[3], 0.f);
      } else if (w == "lampheight" && n >= 2) {  // the pole keeps at least half a unit
        s.lampRise = std::max(v[0], kLampHeight - (kLampPoleTop - kLampPoleBottom) + 0.5f) - kLampHeight;
      } else if (w == "firemask" && n >= 2) {
        s.fireMask = v[0] != 0.f;
      } else if (w == "mountains" && n >= 6) {
        s.hasMountains = true;
        s.mountainLow = v[0];
        s.mountainHigh = std::max(v[1], v[0]);
        std::copy(v + 2, v + 5, s.mountainColor);
      } else if (w == "mountains" && n >= 2 && v[0] == 0.f) {  // "mountains 0": none (a level with its own)
        s.hasMountains = false;
      } else if (w == "deblue" && n >= 2) {
        s.deblue = std::clamp(v[0], 0.f, 1.f);
      } else if (w == "scale" && n >= 3) {
        s.radiusScale = v[0];
        s.pointIntensity = v[1];
      } else if (w == "shadow" && n >= 2) {
        s.shadowRadius = std::max(v[0], 0.f);
        if (n >= 3) s.shadowSize = static_cast<uint32_t>(std::clamp(v[1], 256.f, 8192.f));
        if (n >= 4) s.shadowBias = v[2];
      } else if (w == "sky" && n >= 7) {
        s.hasSky = true;
        std::copy(v, v + 3, s.skyZenith);
        std::copy(v + 3, v + 6, s.skyHorizon);
      } else if (w == "moondisc" && n >= 5) {
        s.moonRadiusDeg = std::max(v[0], 0.f);
        std::copy(v + 1, v + 4, s.moonDisc);
      } else if (w == "stars" && n >= 2) {
        s.starDensity = std::clamp(v[0], 0.f, 0.5f);
      } else if (w == "far" && n >= 3 && v[1] > v[0]) {
        s.fadeNear = v[0];
        s.fadeFar = v[1];
      }
    }
    std::fclose(f);
    return true;
}

// The quality the light files are read at ("quality" lines; set_relight_quality): 0 low, 1 medium, 2 high.
std::atomic_int g_relightQuality{2};

RelightScene load_relight_scene(const std::string& chosen) {
    RelightScene s;
    s.quality = g_relightQuality.load(std::memory_order_relaxed);
    if (chosen.empty()) {
      return s;
    }
    const std::string shared = shared_relight_path(chosen);
    if (!shared.empty()) read_relight_file(shared.c_str(), s);
    const char* path = chosen.c_str();
    if (!read_relight_file(path, s)) return RelightScene{};
    finish_models(s);
    for (const auto& l : s.lamps) {  // each lamp's light, in its globe
      if (s.lights.size() >= kMaxRelightLights - 1) break;  // the last slot is the campfire's
      s.lights.push_back({{l[0], l[1] + kLampLightHeight + s.lampRise, l[2]}, s.lampRadius,
                          {s.lampColor[0], s.lampColor[1], s.lampColor[2]}, true});
    }
    for (const auto& l : s.wallLamps) {  // a wall lantern's, on its globe's axis (no shadow map: few slots, close to a wall)
      if (s.lights.size() >= kMaxRelightLights - 1) break;
      s.lights.push_back({{l[0] + std::sin(l[3]) * kWallReach, l[1], l[2] + std::cos(l[3]) * kWallReach},
                          s.lampRadius * kWallLightRadius, {s.lampColor[0], s.lampColor[1], s.lampColor[2]}, false});
    }
    const RelightLight warm{{}, 0.f, {s.lanternColor[0], s.lanternColor[1], s.lanternColor[2]}, false};
    for (size_t i = 0; i < s.lanterns.size(); ++i) {  // in the middle of the glass; a smaller lantern lights less far
      if (s.lights.size() >= kMaxRelightLights - 1) break;
      const auto& l = s.lanterns[i];
      RelightLight light = warm;
      std::copy(l.begin(), l.begin() + 3, light.pos);
      light.radius = s.lanternRadius * std::clamp(0.5f + 0.2f * l[4], 0.4f, 1.2f);
      if (l[7] > 0.f) light.lantern = static_cast<int>(i);
      s.lights.push_back(light);
    }
    for (const auto& l : s.pathLanterns) {
      if (s.lights.size() >= kMaxRelightLights - 1) break;
      RelightLight light = warm;
      light.pos[0] = l[0];
      light.pos[1] = l[1] + kPathLanternLight;
      light.pos[2] = l[2];
      light.radius = s.lanternRadius * 0.5f;
      s.lights.push_back(light);
    }
    if (s.hasBeacon && s.lights.size() < kMaxRelightLights - 1) {  // the beacon's lamp lights its own lamp room
      s.lights.push_back({{s.beaconPos[0], s.beaconPos[1], s.beaconPos[2]}, kBeaconLampRadius,
                          {s.beaconColor[0], s.beaconColor[1], s.beaconColor[2]}, false});
    }
    s.loaded = true;
    Log.info("Reimagined: {} lights, moon {}, {} unlit, {} hidden, {} opaque and {} emissive textures, sky {}, quality "
             "{}, from {}{}",
             s.lights.size(), s.hasMoon ? "on" : "off", s.unlit.size(), s.hidden.size(), s.opaque.size(),
             s.emissive.size(), s.hasSky ? "on" : "off", s.quality == 0 ? "low" : s.quality == 1 ? "medium" : "high",
             path, shared.empty() ? "" : " after " + shared);
    return s;
}

// The light file as last loaded. Scenes are never freed: a reader on another thread may still hold the one it took, and
// the GPU caches below (props, globes, the moon's picture) tell scenes apart by address. So a scene is kept per file and
// quality, and used again while the file is unchanged (same size and time): changing levels or the quality back and
// forth adds none, only a reload (dev menu "reimagined reload") or an edited file does.
std::atomic<const RelightScene*> g_relightScene{nullptr};
std::atomic_bool g_relightOn{true};
std::atomic_uint g_relightGeneration{1};

struct LoadedScene {
  std::string path;
  int quality = 2;
  std::filesystem::file_time_type time, sharedTime;  // the level's file and the shared one beside it
  std::uintmax_t size = 0, sharedSize = 0;
  const RelightScene* scene = nullptr;
};
std::mutex g_loadedScenesMutex;
std::vector<LoadedScene> g_loadedScenes;

// The scene for the light file chosen now: the one kept for it while it and the shared file are unchanged, unless
// `reload`.
const RelightScene* scene_for_chosen_file(bool reload) {
  const std::string path = chosen_relight_path();
  std::error_code ec;
  const auto time = path.empty() ? std::filesystem::file_time_type{} : std::filesystem::last_write_time(path, ec);
  const std::uintmax_t size = path.empty() || ec ? 0 : std::filesystem::file_size(path, ec);
  if (ec) {  // missing or unreadable: never kept, so the file is looked for again next time
    return new RelightScene(load_relight_scene(path));
  }
  const std::string shared = path.empty() ? std::string{} : shared_relight_path(path);
  std::error_code sharedError;
  const auto sharedTime =
      shared.empty() ? std::filesystem::file_time_type{} : std::filesystem::last_write_time(shared, sharedError);
  const std::uintmax_t sharedSize = shared.empty() || sharedError ? 0 : std::filesystem::file_size(shared, sharedError);
  std::lock_guard lock(g_loadedScenesMutex);
  const int quality = g_relightQuality.load(std::memory_order_relaxed);
  auto it = std::find_if(g_loadedScenes.begin(), g_loadedScenes.end(),
                         [&](const LoadedScene& s) { return s.path == path && s.quality == quality; });
  if (it != g_loadedScenes.end() && !reload && it->time == time && it->size == size && it->sharedTime == sharedTime &&
      it->sharedSize == sharedSize)
    return it->scene;
  const RelightScene* scene = new RelightScene(load_relight_scene(path));
  if (it == g_loadedScenes.end()) g_loadedScenes.push_back({path, quality, time, sharedTime, size, sharedSize, scene});
  else *it = {path, quality, time, sharedTime, size, sharedSize, scene};
  return scene;
}

const RelightScene& relight_scene() {
  const RelightScene* scene = g_relightScene.load(std::memory_order_acquire);
  if (scene == nullptr) {
    static std::mutex mutex;
    std::lock_guard lock(mutex);
    scene = g_relightScene.load(std::memory_order_acquire);
    if (scene == nullptr) {
      scene = scene_for_chosen_file(false);
      g_relightScene.store(scene, std::memory_order_release);
    }
  }
  return *scene;
}

struct RelightParams {
  std::array<float, 4> moonDir;   // view space, toward the moon; w = 1 when there is a moon
  std::array<float, 4> moonColor; // w = how dark its shadows are ("moonshadow")
  std::array<float, 4> ambient;
  std::array<float, 4> info;      // light count, fade near, fade far, shadow-only view
  std::array<std::array<float, 4>, 4> shadow; // view space to shadow clip space (rows)
  std::array<float, 4> shadowInfo; // on, size, normal offset (units), bias (depth)
  std::array<float, 4> firePos;    // view space; w = 1 when there is a fire
  std::array<float, 4> fireInfo;   // size, unused, time (s), flicker
  std::array<float, 4> fireUp;     // world up in view space
  std::array<float, 4> fireEast;   // world +x in view space
  std::array<float, 4> beaconPos;   // view space; w = 1 when there is a beacon
  std::array<float, 4> beaconDir;   // the beam's way, view space; w = its length
  std::array<float, 4> beaconInfo;  // radius at the lamp, widening per unit, surface strength, air strength
  std::array<float, 4> beaconColor;
  std::array<std::array<float, 4>, kMaxLampShadows * 4> lampShadow;  // each: view space to its map's clip (rows)
  std::array<float, 4> lampInfo;   // map size, near, bias (units), tan(half the view)
  std::array<std::array<float, 4>, kMaxRelightLights * 2> lights; // (view pos, radius), (colour, 0)
};

// View matrix votes: this frame's solid perspective draws' position matrices.
struct MatrixVote {
  std::array<float, 12> m;
  uint32_t n;
  float projX, projY;  // the projection's x and y scales it was drawn with
};
std::array<MatrixVote, 16> g_votes;
size_t g_voteCount = 0;
// This frame's shadow uniform copies (their projections' offsets in the staging buffer).
std::vector<size_t> g_shadowOffsets;
std::array<std::vector<size_t>, kMaxLampShadows> g_lampShadowOffsets;  // per lamp map, like g_shadowOffsets
LampShadowTargets g_lampShadowTargets;
std::array<wgpu::Texture, kMaxLampShadows + 4> g_lampShadowTextures;
uint32_t g_lampShadowSamples = 0;
uint32_t g_lampShadowGeneration = 0;  // counts the lamp maps' textures being made anew (kept maps are gone)
// The lamp maps' slots (plan_lamp_shadows): each one's light (kNoLampLight: free), which are drawn this frame and
// which hold their lamp's map.
constexpr uint32_t kNoLampLight = UINT32_MAX;
struct LampSlots {
  std::array<uint32_t, kMaxLampShadows> light = [] {
    std::array<uint32_t, kMaxLampShadows> a{};
    a.fill(UINT32_MAX);
    return a;
  }();
  uint32_t due = 0, ready = 0, turn = 0, generation = UINT32_MAX;
  const RelightScene* scene = nullptr;
};
LampSlots g_lampSlots;
// Half the depth range of the shadow map, in units along the moon's direction.
constexpr float kShadowDepth = 200.f;

ShadowTargets g_shadowTargets;
// Reimagined smooth normals (normal_target): the EFB's size and samples, RGBA16Float.
wgpu::Texture g_normalTexture;
wgpu::TextureView g_normalView;
wgpu::Extent3D g_normalSize{};
uint32_t g_normalSamples = 0;
std::array<wgpu::Texture, 5> g_shadowTextures;
uint32_t g_shadowSamples = 0;

// The moon's shadow camera for a view matrix `v` (rows of a 3x4, view = R * world + t): an orthographic box `radius`
// round a point ahead of the camera, snapped to the map's texels (so it doesn't shimmer as the camera moves), depth
// reversed (nearer the moon = larger). Returned as view space to shadow clip space.
std::array<float, 16> shadow_matrix(const std::array<float, 12>& v, const float* d, float radius, uint32_t size) {
  const float R[3][3] = {{v[0], v[1], v[2]}, {v[4], v[5], v[6]}, {v[8], v[9], v[10]}};
  const float t[3] = {v[3], v[7], v[11]};
  float cam[3], fwd[3];
  for (int i = 0; i < 3; ++i) {
    cam[i] = -(R[0][i] * t[0] + R[1][i] * t[1] + R[2][i] * t[2]);
    fwd[i] = -R[2][i];
  }
  const auto dot = [](const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
  float upRef[3] = {0.f, 1.f, 0.f};
  if (std::abs(d[1]) > 0.99f) {
    upRef[1] = 0.f;
    upRef[2] = 1.f;
  }
  float up[3], right[3];
  const float k = dot(upRef, d);
  for (int i = 0; i < 3; ++i) up[i] = upRef[i] - d[i] * k;
  const float ul = std::sqrt(dot(up, up));
  for (float& c : up) c /= ul;
  // right = up x d, so right x up = d: the same handedness as a camera (triangle winding, culling, unchanged).
  right[0] = up[1] * d[2] - up[2] * d[1];
  right[1] = up[2] * d[0] - up[0] * d[2];
  right[2] = up[0] * d[1] - up[1] * d[0];
  // Centre: ahead of the camera along its horizontal forward.
  float flat[3] = {fwd[0], 0.f, fwd[2]};
  const float fl = std::sqrt(dot(flat, flat));
  float centre[3];
  for (int i = 0; i < 3; ++i) centre[i] = cam[i] + (fl > 1e-4f ? flat[i] / fl : 0.f) * radius * 0.5f;
  const float texel = 2.f * radius / static_cast<float>(size);
  const float cx = std::round(dot(right, centre) / texel) * texel;
  const float cy = std::round(dot(up, centre) / texel) * texel;
  const float cz = dot(d, centre);
  // World to shadow clip (rows of a 3x4; the fourth row is 0 0 0 1).
  const float W[3][4] = {
      {right[0] / radius, right[1] / radius, right[2] / radius, -cx / radius},
      {up[0] / radius, up[1] / radius, up[2] / radius, -cy / radius},
      {d[0] / (2.f * kShadowDepth), d[1] / (2.f * kShadowDepth), d[2] / (2.f * kShadowDepth),
       (kShadowDepth - cz) / (2.f * kShadowDepth)},
  };
  // Times view to world = [R^T | cam].
  std::array<float, 16> m{};
  for (int r = 0; r < 3; ++r) {
    for (int c = 0; c < 3; ++c) m[r * 4 + c] = W[r][0] * R[c][0] + W[r][1] * R[c][1] + W[r][2] * R[c][2];
    m[r * 4 + 3] = W[r][0] * cam[0] + W[r][1] * cam[1] + W[r][2] * cam[2] + W[r][3];
  }
  m[15] = 1.f;
  return m;
}

// A lamp's shadow map: from `light` (world) straight down, a perspective view kLampShadowTanHalf wide each way, depth
// reversed as near / distance. Returned as view space to its clip space (rows of a 4x4). Screen right is world +x and
// screen up world -z, so right x up points back at the lamp, as in a camera (winding and culling unchanged).
std::array<float, 16> lamp_shadow_matrix(const std::array<float, 12>& v, const float* light) {
  const float R[3][3] = {{v[0], v[1], v[2]}, {v[4], v[5], v[6]}, {v[8], v[9], v[10]}};
  const float t[3] = {v[3], v[7], v[11]};
  float cam[3];
  for (int i = 0; i < 3; ++i) cam[i] = -(R[0][i] * t[0] + R[1][i] * t[1] + R[2][i] * t[2]);
  const float k = 1.f / kLampShadowTanHalf;
  const float W[4][4] = {
      {k, 0.f, 0.f, -light[0] * k},
      {0.f, 0.f, -k, light[2] * k},
      {0.f, 0.f, 0.f, kLampShadowNear},
      {0.f, -1.f, 0.f, light[1]},
  };
  std::array<float, 16> m{};
  for (int r = 0; r < 4; ++r) {
    for (int c = 0; c < 3; ++c) m[r * 4 + c] = W[r][0] * R[c][0] + W[r][1] * R[c][1] + W[r][2] * R[c][2];
    m[r * 4 + 3] = W[r][0] * cam[0] + W[r][1] * cam[1] + W[r][2] * cam[2] + W[r][3];
  }
  return m;
}

// Every pass's parameters.
struct Params {
  Mat4x4<float> inverseProjection; // clip -> view, used as vec4f(ndc, 1.0) * inv_proj like the GX shader's proj
  Mat4x4<float> projection;
  std::array<float, 4> viewport; // left, top, width, height (EFB pixels)
  std::array<float, 4> depthMap; // stored depth = x + ndc z * y
  std::array<float, 4> sizes;    // EFB width, height; occlusion target width, height
  std::array<float, 4> ao;       // radius, intensity, bias, strength
  std::array<float, 4> ao2;      // angle bias, near fade start, near fade end, unused
  std::array<float, 4> misc; // view mode, longest radius share of height (depth view: its distance), fade start, end
  std::array<float, 4> ink;  // line width (EFB pixels), darkness, unused, fade start
  std::array<float, 4> ink2; // fade end, unused
};
static_assert(sizeof(Params) == 256);

constexpr const char* kStageWgsl = R"""(
struct Params {
    inv_proj: mat4x4f,
    proj: mat4x4f,
    viewport: vec4f,
    depth_map: vec4f,
    sizes: vec4f,
    ao: vec4f,
    ao2: vec4f,
    misc: vec4f,
    ink: vec4f,
    ink2: vec4f,
};
@group(0) @binding(0) var<uniform> params: Params;
@group(0) @binding(1) var depth_tex: EfbDepth;
@group(0) @binding(2) var ao_tex: texture_2d<f32>;
struct Relight {
    moon_dir: vec4f,
    moon_color: vec4f,
    ambient: vec4f,
    info: vec4f,
    shadow: array<vec4f, 4>,
    shadow_info: vec4f,
    fire_pos: vec4f,
    fire_info: vec4f,
    fire_up: vec4f,
    fire_east: vec4f,
    beacon_pos: vec4f,
    beacon_dir: vec4f,
    beacon_info: vec4f,
    beacon_color: vec4f,
    lamp_shadow: array<vec4f, 16>,
    lamp_info: vec4f,
    lights: array<vec4f, 64>,
};
@group(0) @binding(3) var<uniform> relight: Relight;
@group(0) @binding(4) var shadow_tex: EfbDepth;
@group(0) @binding(5) var lamp_tex0: EfbDepth;
@group(0) @binding(6) var lamp_tex1: EfbDepth;
@group(0) @binding(7) var lamp_tex2: EfbDepth;
@group(0) @binding(8) var lamp_tex3: EfbDepth;
// Reimagined smooth normals: what the relit draws with vertex normals wrote before the stage (view space; a = 1 where
// there is one, 0 where the depth's facets are all there is).
@group(0) @binding(9) var normal_tex: EfbNormal;

// How much of the moon reaches view-space point `c` (normal `n`): 3x3 samples of the moon's depth map (depth
// reversed: an occluder is nearer the moon, so larger). Outside the map: lit.
fn moon_shadow(c: vec3f, n: vec3f) -> f32 {
    if (relight.shadow_info.x == 0.0) {
        return 1.0;
    }
    let p = vec4f(c + n * relight.shadow_info.z, 1.0);
    let s = vec3f(dot(relight.shadow[0], p), dot(relight.shadow[1], p), dot(relight.shadow[2], p));
    let size = relight.shadow_info.y;
    let uv = vec2f(s.x * 0.5 + 0.5, 0.5 - s.y * 0.5) * size;
    if (any(uv < vec2f(0.0)) || any(uv >= vec2f(size)) || s.z <= 0.0 || s.z >= 1.0) {
        return 1.0;
    }
    // 3x3 texels of comparisons, each bilinearly filtered: 4x4 samples weighted by where the point falls in its texel,
    // so the edge moves smoothly instead of in texel steps.
    let last = vec2i(i32(size) - 1);
    let t = uv - 0.5;
    let base = vec2i(floor(t));
    let f = t - floor(t);
    var wx = array<f32, 4>(1.0 - f.x, 1.0, 1.0, f.x);
    var wy = array<f32, 4>(1.0 - f.y, 1.0, 1.0, f.y);
    var lit = 0.0;
    for (var j = 0; j < 4; j++) {
        for (var i = 0; i < 4; i++) {
            let d = textureLoad(shadow_tex, clamp(base + vec2i(i - 1, j - 1), vec2i(0), last), 0);
            lit += wx[i] * wy[j] * select(0.0, 1.0, d <= s.z + relight.shadow_info.w);
        }
    }
    return lit / 9.0;
}

const SAMPLES = 12;
const TURNS = 7.0;
const TAU = 6.2831853;

@vertex
fn vs_main(@builtin(vertex_index) i: u32) -> @builtin(position) vec4f {
    let p = array(vec2f(-1.0, 1.0), vec2f(-1.0, -3.0), vec2f(3.0, 1.0));
    return vec4f(p[i], 0.0, 1.0);
}

fn efb_depth(p: vec2i) -> f32 {
    let size = vec2i(params.sizes.xy);
    return textureLoad(depth_tex, clamp(p, vec2i(0), size - 1), 0);
}

// The view-space position of the surface at EFB pixel `p` (its centre), w = 1; w = 0 where nothing solid is drawn.
// Undoes the GX shader's projection (clip = vec4f(view, 1.0) * proj) and the viewport's depth range.
fn view_pos(p: vec2i) -> vec4f {
    let d = efb_depth(p);
    let ndc_z = (d - params.depth_map.x) / params.depth_map.y;
    if (d <= 0.0 || ndc_z <= 0.0) {
        return vec4f(0.0);
    }
    let uv = (vec2f(p) + 0.5 - params.viewport.xy) / params.viewport.zw;
    let v = vec4f(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, ndc_z, 1.0) * params.inv_proj;
    return vec4f(v.xyz / v.w, 1.0);
}

// The surface's normal, from the neighbours on the side where the depth changes least (so silhouettes don't bend it),
// facing the camera.
fn normal_at(p: vec2i, c: vec3f) -> vec3f {
    let r = view_pos(p + vec2i(1, 0));
    let l = view_pos(p - vec2i(1, 0));
    let d = view_pos(p + vec2i(0, 1));
    let u = view_pos(p - vec2i(0, 1));
    let use_r = r.w > 0.0 && (l.w == 0.0 || abs(r.z - c.z) < abs(c.z - l.z));
    let use_d = d.w > 0.0 && (u.w == 0.0 || abs(d.z - c.z) < abs(c.z - u.z));
    let dx = select(select(vec3f(0.0), c - l.xyz, l.w > 0.0), r.xyz - c, use_r);
    let dy = select(select(vec3f(0.0), c - u.xyz, u.w > 0.0), d.xyz - c, use_d);
    var n = cross(dx, dy);
    if (dot(n, n) < 1e-12) {
        return normalize(-c);
    }
    n = normalize(n);
    return select(-n, n, dot(n, -c) > 0.0);
}

// Interleaved gradient noise: a different sampling spin per pixel, which the blur averages out.
fn noise(p: vec2f) -> f32 {
    return fract(52.9829189 * fract(dot(p, vec2f(0.06711056, 0.00583715))));
}

// The occlusion at an occlusion-target pixel (half the EFB's size): (occlusion, distance), 1 = none.
@fragment
fn fs_ao(@builtin(position) pos: vec4f) -> @location(0) vec4f {
    let p = vec2i(pos.xy) * 2;
    let c4 = view_pos(p);
    if (c4.w == 0.0) {
        return vec4f(1.0, 0.0, 0.0, 0.0);
    }
    let c = c4.xyz;
    let dist = abs(c.z);
    if (dist >= params.misc.w) {
        return vec4f(1.0, dist, 0.0, 0.0);
    }
    let n = normal_at(p, c);
    let radius = params.ao.x;
    let focal = abs(params.proj[1].y) * params.viewport.w * 0.5;
    let radius_px = min(radius * focal / dist, params.sizes.y * params.misc.y);
    if (radius_px < 2.0) {
        return vec4f(1.0, dist, 0.0, 0.0);
    }
    let spin = noise(pos.xy) * TAU;
    let r2 = radius * radius;
    var sum = 0.0;
    for (var i = 0; i < SAMPLES; i++) {
        let a = (f32(i) + 0.5) / f32(SAMPLES);
        let angle = a * TURNS * TAU + spin;
        let q4 = view_pos(p + vec2i(round(vec2f(cos(angle), sin(angle)) * a * radius_px)));
        if (q4.w == 0.0) {
            continue;
        }
        let v = q4.xyz - c;
        let vv = dot(v, v);
        let f = max(r2 - vv, 0.0);
        sum += f * f * f * max((dot(v, n) - params.ao2.x * sqrt(vv) - params.ao.z * dist) / (vv + 0.01 * r2), 0.0);
    }
    let ao = max(0.0, 1.0 - sum * params.ao.y * 5.0 / (r2 * r2 * r2 * f32(SAMPLES)));
    let fade = max(smoothstep(params.misc.z, params.misc.w, dist), 1.0 - smoothstep(params.ao2.y, params.ao2.z, dist));
    return vec4f(mix(ao, 1.0, fade), dist, 0.0, 0.0);
}

// A 9-tap Gaussian along `dir` that only mixes pixels at about the same distance (edges stay sharp).
fn blur(pos: vec4f, dir: vec2i) -> vec4f {
    let p = vec2i(pos.xy);
    let size = vec2i(params.sizes.zw);
    let centre = textureLoad(ao_tex, p, 0);
    if (centre.y == 0.0) {
        return centre;
    }
    var weights = array(0.1946, 0.1216, 0.0541, 0.0162);
    var sum = centre.x * 0.2270;
    var total = 0.2270;
    let tolerance = centre.y * 0.04 + 0.05;
    for (var i = 1; i <= 4; i++) {
        for (var s = -1; s <= 1; s += 2) {
            let t = textureLoad(ao_tex, clamp(p + dir * i * s, vec2i(0), size - 1), 0);
            let k = weights[i - 1] * max(0.0, 1.0 - abs(t.y - centre.y) / tolerance);
            sum += t.x * k;
            total += k;
        }
    }
    return vec4f(sum / total, centre.y, 0.0, 0.0);
}

@fragment
fn fs_blur_h(@builtin(position) pos: vec4f) -> @location(0) vec4f {
    return blur(pos, vec2i(1, 0));
}

@fragment
fn fs_blur_v(@builtin(position) pos: vec4f) -> @location(0) vec4f {
    return blur(pos, vec2i(0, 1));
}

// The occlusion at an EFB pixel: the four nearest occlusion texels, weighted by position and by how close their
// distance is to this pixel's (so a foreground edge does not take the background's occlusion, or the reverse).
fn ao_at(p: vec2i) -> f32 {
    let c4 = view_pos(p);
    if (c4.w == 0.0) {
        return 1.0;
    }
    let dist = abs(c4.z);
    let size = vec2i(params.sizes.zw);
    let h = (vec2f(p) + 0.5) * 0.5 - 0.5;
    let base = vec2i(floor(h));
    let f = h - floor(h);
    let tolerance = dist * 0.05 + 0.05;
    var sum = 0.0;
    var total = 0.0;
    for (var j = 0; j < 2; j++) {
        for (var i = 0; i < 2; i++) {
            let t = textureLoad(ao_tex, clamp(base + vec2i(i, j), vec2i(0), size - 1), 0);
            let k = select(1.0 - f.x, f.x, i == 1) * select(1.0 - f.y, f.y, j == 1) *
                    max(0.001, 1.0 - abs(t.y - dist) / tolerance);
            sum += t.x * k;
            total += k;
        }
    }
    return sum / total;
}

// Ambient occlusion: multiplied into the solid scene.
@fragment
fn fs_apply(@builtin(position) pos: vec4f) -> @location(0) vec4f {
    let k = mix(1.0, ao_at(vec2i(pos.xy)), params.ao.w);
    return vec4f(k, k, k, 1.0);
}

// Debug views.
@fragment
fn fs_ao_view(@builtin(position) pos: vec4f) -> @location(0) vec4f {
    let k = ao_at(vec2i(pos.xy));
    return vec4f(k, k, k, 1.0);
}

// Cartoon ink. A flat surface's inverse distance changes evenly across the picture (even seen at a grazing angle), so
// a kink in it, along any of four directions, is a silhouette; only the nearer side inks, so the line sits on the
// object. A pixel inks only when one side drops away, not both: in something thinner than two lines (grass, a stem, a
// tail's tip) both do, and it keeps its colour instead of turning black. Bold is the same test at a wider reach. It
// does not ink creases: that tore up small and curved things.
const INK_KINK_LOW = 0.06;
const INK_KINK_HIGH = 0.18;
fn ink_at(p: vec2i) -> f32 {
    let c4 = view_pos(p);
    if (c4.w == 0.0) {
        return 0.0;
    }
    let c = c4.xyz;
    let dist = abs(c.z);
    let r = max(1, i32(round(params.ink.x)));
    var dirs = array(vec2i(1, 0), vec2i(0, 1), vec2i(1, 1), vec2i(1, -1));
    var ink = 0.0;
    for (var i = 0; i < 4; i++) {
        let a4 = view_pos(p + dirs[i] * r);
        let b4 = view_pos(p - dirs[i] * r);
        // Nothing drawn counts as infinitely far.
        let inv_a = select(0.0, 1.0 / abs(a4.z), a4.w > 0.0);
        let inv_b = select(0.0, 1.0 / abs(b4.z), b4.w > 0.0);
        let inv_c = 1.0 / dist;
        let kink = abs(inv_a + inv_b - 2.0 * inv_c) / inv_c;
        let one_side = (inv_a < inv_c * 0.98) != (inv_b < inv_c * 0.98);
        ink = max(ink, select(0.0, smoothstep(INK_KINK_LOW, INK_KINK_HIGH, kink), one_side));
    }
    return ink * (1.0 - smoothstep(params.ink.w, params.ink2.x, dist));
}

// Multiplied into the solid scene.
@fragment
fn fs_ink(@builtin(position) pos: vec4f) -> @location(0) vec4f {
    let k = 1.0 - ink_at(vec2i(pos.xy)) * params.ink.y;
    return vec4f(k, k, k, 1.0);
}

// Debug view: the lines alone, black on white.
@fragment
fn fs_ink_view(@builtin(position) pos: vec4f) -> @location(0) vec4f {
    let k = 1.0 - ink_at(vec2i(pos.xy));
    return vec4f(k, k, k, 1.0);
}

// The shadow maps of the nearest lamps (each looks straight down from its globe, a wide perspective; depth reversed,
// near / distance), one texture each: WGSL has no arrays of textures.
fn lamp_depth(k: i32, p: vec2i) -> f32 {
    var d = 0.0;
    switch k {
        case 0: { d = textureLoad(lamp_tex0, p, 0); }
        case 1: { d = textureLoad(lamp_tex1, p, 0); }
        case 2: { d = textureLoad(lamp_tex2, p, 0); }
        default: { d = textureLoad(lamp_tex3, p, 0); }
    }
    return d;
}

// How much of lamp shadow map `k`'s light reaches view-space point `c` (normal `n`), filtered like the moon's. Outside
// the map (above the lamp, or beyond its view): lit.
fn lamp_shadow(k: i32, c: vec3f, n: vec3f) -> f32 {
    let size = relight.lamp_info.x;
    let z_near = relight.lamp_info.y;
    let m0 = relight.lamp_shadow[k * 4];
    let m1 = relight.lamp_shadow[k * 4 + 1];
    let m2 = relight.lamp_shadow[k * 4 + 2];
    let m3 = relight.lamp_shadow[k * 4 + 3];
    let dist = dot(m3, vec4f(c, 1.0));
    if (dist <= z_near) {
        return 1.0;
    }
    // Pushed out along the normal by a texel and a half there (texels grow with the distance from the lamp).
    let texel = 2.0 * relight.lamp_info.w * dist / size;
    let p = vec4f(c + n * texel * 1.5, 1.0);
    let s = vec4f(dot(m0, p), dot(m1, p), dot(m2, p), dot(m3, p));
    if (s.w <= z_near) {
        return 1.0;
    }
    let ndc = s.xy / s.w;
    if (any(abs(ndc) >= vec2f(1.0))) {
        return 1.0;
    }
    let uv = vec2f(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5) * size;
    let last = vec2i(i32(size) - 1);
    let t = uv - 0.5;
    let base = vec2i(floor(t));
    let f = t - floor(t);
    var wx = array<f32, 4>(1.0 - f.x, 1.0, 1.0, f.x);
    var wy = array<f32, 4>(1.0 - f.y, 1.0, 1.0, f.y);
    let reach = s.w - relight.lamp_info.z;
    var lit = 0.0;
    for (var j = 0; j < 4; j++) {
        for (var i = 0; i < 4; i++) {
            let d = lamp_depth(k, clamp(base + vec2i(i - 1, j - 1), vec2i(0), last));
            // Stored near / distance; 0 = nothing there.
            let blocker = select(1e9, z_near / max(d, 1e-9), d > 0.0);
            lit += wx[i] * wy[j] * select(0.0, 1.0, blocker >= reach);
        }
    }
    return lit / 9.0;
}

// Relighting: the light falling on the solid scene's surface at EFB pixel `p` (1 = the texture as drawn), from the
// ambient, the moon and the point lights; where nothing solid is drawn, 1.
fn light_at(p: vec2i) -> vec3f {
    let c4 = view_pos(p);
    if (c4.w == 0.0) {
        return vec3f(1.0);
    }
    let c = c4.xyz;
    let n = lit_normal(p, c);
    if (relight.info.w == 1.0) {
        return vec3f(moon_shadow(c, n) * 2.0);  // debug view 6: the moon's shadow alone
    }
    var light = relight.ambient.rgb;
    if (relight.moon_dir.w > 0.0) {
        let facing = max(dot(n, relight.moon_dir.xyz), 0.0);
        if (facing > 0.0) {
            light += relight.moon_color.rgb * facing * mix(1.0, moon_shadow(c, n), relight.moon_color.w);
        }
    }
    let count = i32(relight.info.x);
    for (var i = 0; i < count; i++) {
        let lp = relight.lights[i * 2];
        let to_light = lp.xyz - c;
        let d = length(to_light);
        let f = clamp(1.0 - (d * d) / (lp.w * lp.w), 0.0, 1.0);
        let lambert = max(dot(n, to_light / max(d, 1e-4)), 0.0);
        if (f <= 0.0 || lambert <= 0.0) {
            continue;
        }
        let colour = relight.lights[i * 2 + 1];
        let blocked = select(1.0, lamp_shadow(i32(colour.w) - 1, c, n), colour.w > 0.5);
        light += colour.rgb * f * f * lambert * blocked;
    }
    if (relight.fire_pos.w > 0.0) {
        light *= fire_ground(c).x;
    }
    return mix(light, vec3f(1.0), smoothstep(relight.info.y, relight.info.z, length(c))) + beacon_surface(c, n);
}

// Reimagined lighthouse ("beacon"): a beam turning round its lamp. Its width at `s` units out from the lamp.
fn beacon_width(s: f32) -> f32 {
    return relight.beacon_info.x + relight.beacon_info.y * s;
}

// The beam's light on a surface at c (view space), normal n. It reaches farther than it shows in the air.
fn beacon_surface(c: vec3f, n: vec3f) -> vec3f {
    if (relight.beacon_pos.w == 0.0) {
        return vec3f(0.0);
    }
    let rel = c - relight.beacon_pos.xyz;
    let a = relight.beacon_dir.xyz;
    let len = relight.beacon_dir.w;
    let s = dot(rel, a);
    if (s <= 0.5 || s >= len * 1.6) {
        return vec3f(0.0);
    }
    let perp = length(rel - a * s);
    let w = beacon_width(s) * 1.3;
    let k = exp(-(perp * perp) / (w * w));
    let lambert = max(dot(n, -rel / max(length(rel), 1e-4)), 0.0);
    let reach = 1.0 - smoothstep(len * 0.6, len * 1.6, s);
    return relight.beacon_color.rgb * relight.beacon_info.z * k * lambert * reach;
}

// The beam in the air along the camera ray `dir` (view space), hidden behind the scene `scene_dist` away: the soft
// tube's brightness where the ray passes closest to its axis, more where the ray runs along it; and the lamp, flaring
// when the beam turns towards the camera.
fn beacon_air(dir: vec3f, scene_dist: f32) -> vec3f {
    let p = relight.beacon_pos.xyz;
    let a = relight.beacon_dir.xyz;
    let len = relight.beacon_dir.w;
    let colour = relight.beacon_color.rgb;
    // the closest points of the ray (from the camera) and the axis (from the lamp)
    let b = dot(dir, a);
    let d = -dot(dir, p);
    let e = -dot(a, p);
    let den = 1.0 - b * b;
    let s = clamp(select((e - b * d) / den, e, den < 1e-5), 0.0, len);
    let q = p + a * s;
    let t = max(dot(q, dir), 0.0);
    let perp = length(dir * t - q);
    let w = beacon_width(s);
    let k = exp(-(perp * perp) / (w * w));
    let chord = min(inverseSqrt(max(den, 1e-4)), 6.0);
    let seen = clamp((scene_dist - t) / w + 0.5, 0.0, 1.0);
    let fade = (1.0 - s / len) * smoothstep(0.0, 1.5, s);
    var col = colour * relight.beacon_info.w * k * chord * fade * seen / (1.0 + 0.25 * w);
    // the lamp
    let tl = max(dot(p, dir), 0.0);
    let pd = length(dir * tl - p) / (0.3 + 0.006 * tl);
    let toward = max(dot(a, -normalize(p)), 0.0);
    let flare = pow(toward, 12.0);
    let lamp_seen = select(0.0, 1.0, length(p) < scene_dist + 1.0);
    col += colour * lamp_seen * (exp(-pd * 1.5) * 0.6 + exp(-pd * 0.25) * 0.35 * flare);
    return col;
}

// The normal the light shades by: the smooth one a relit draw with vertex normals wrote (normal_tex), facing the
// camera, else the depth buffer's (flat per triangle).
fn lit_normal(p: vec2i, c: vec3f) -> vec3f {
    let size = vec2i(params.sizes.xy);
    if (relight.info.w == 2.0) {
        return normal_at(p, c);  // debug view 7: the depth-derived (flat) normals, for comparison
    }
    let drawn = textureLoad(normal_tex, clamp(p, vec2i(0), size - 1), 0);
    if (drawn.a > 0.5 && dot(drawn.xyz, drawn.xyz) > 0.25) {
        let n = normalize(drawn.xyz);
        return select(-n, n, dot(n, -c) > 0.0);
    }
    return normal_at(p, c);
}

// Reimagined campfire ("fire" in the light file): the scorched ground and its logs darken the light here; the flame and
// the embers are added by fs_fire.
fn fire_ground(c: vec3f) -> vec2f {  // x: light multiplier, y: ember glow
    let rel = c - relight.fire_pos.xyz;
    let up = relight.fire_up.xyz;
    let h = dot(rel, up);
    if (abs(h) > 0.4) {
        return vec2f(1.0, 0.0);
    }
    let e = relight.fire_east.xyz;
    let q = vec2f(dot(rel, e), dot(rel, cross(up, e)));
    let r = length(q);
    let s = relight.fire_info.x;  // size (the patch's radius)
    var m = mix(0.3, 1.0, smoothstep(0.3 * s, s, r));
    var glow = (1.0 - smoothstep(0.0, 0.45 * s, r)) * 0.8;
    // The logs' feet glow where they sit in the fire.
    if (h > 0.0 && h < 0.35 * s && r < 0.6 * s) {
        glow = max(glow, (1.0 - smoothstep(0.1 * s, 0.6 * s, r)) * (1.0 - h / (0.35 * s)));
    }
    return vec2f(m, glow);
}

fn fire_hash(p: vec2f) -> f32 {
    return fract(sin(dot(p, vec2f(127.1, 311.7))) * 43758.5453);
}
fn fire_noise(p: vec2f) -> f32 {
    let i = floor(p);
    let f = p - i;
    let u = f * f * (3.0 - 2.0 * f);
    return mix(mix(fire_hash(i), fire_hash(i + vec2f(1.0, 0.0)), u.x),
               mix(fire_hash(i + vec2f(0.0, 1.0)), fire_hash(i + vec2f(1.0, 1.0)), u.x), u.y);
}

// Added over the lit scene: the flame (a camera-facing sheet through the fire, hidden behind nearer surfaces), a soft
// glow round it and the embers on the ground.
// Where the camera ray `dir` (view space) meets the flame's sheet (upright through the fire, facing the camera): across
// and up it in fire sizes, and the distance; w = 0 when it misses.
fn flame_hit(dir: vec3f) -> vec4f {
    let base = relight.fire_pos.xyz;
    let up = relight.fire_up.xyz;
    let nrm = normalize(base - up * dot(base, up));
    let denom = dot(dir, nrm);
    if (abs(denom) <= 1e-4) {
        return vec4f(0.0);
    }
    let dist = dot(base, nrm) / denom;
    if (dist <= 0.0) {
        return vec4f(0.0);
    }
    let q = dir * dist - base;
    let right = normalize(cross(up, nrm));
    let s = relight.fire_info.x;
    return vec4f(dot(q, right) / s, dot(q, up) / s, dist, 1.0);
}

// The flame at (x, y) on its sheet: density (0 outside), how far up (0..1), distance from its middle line (0..1 inside).
// A teardrop: rounded at the bottom, widest a quarter of the way up, a point at the top, swaying and licking.
fn flame_shape(x: f32, y: f32) -> vec3f {
    let t = relight.fire_info.z;
    let foot = 0.25;
    let height = 2.5;
    if (y <= foot || y >= height) {
        return vec3f(0.0, 0.0, 1.0);
    }
    let v = clamp((y - foot) / (height - foot), 0.0, 1.0);
    let sway = (fire_noise(vec2f(y * 2.0 - t * 3.0, t * 0.7)) - 0.5) * 0.3 * v;
    let shape = smoothstep(0.0, 0.22, v) * pow(1.0 - v, 0.85);
    let width = 0.62 * shape * (0.88 + 0.24 * fire_noise(vec2f(t * 4.0, y * 3.0)));
    let lick = fire_noise(vec2f(x * 5.0, y * 4.0 - t * 5.0));
    let d = abs(x - sway) / max(width, 1e-3);
    return vec3f(smoothstep(0.0, 0.12, (1.0 - d) - v * 0.5 * (1.0 - lick)), v, d);
}

fn camera_ray(frag: vec2f) -> vec3f {
    let uv = (frag - params.viewport.xy) / params.viewport.zw;
    let r4 = vec4f(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.5, 1.0) * params.inv_proj;
    return normalize(r4.xyz / r4.w);
}

// The flame's solid middle into the depth buffer (after its colour is added), so the game's late see-through draws
// behind it (Scooby's footprints) are hidden there while anything in front of it (Scooby) still draws over it.
@fragment
fn fs_fire_depth(@builtin(position) pos: vec4f) -> @builtin(frag_depth) f32 {
    let dir = camera_ray(pos.xy);
    let hit = flame_hit(dir);
    if (hit.w == 0.0) {
        discard;
    }
    if (flame_shape(hit.x, hit.y).x < 0.5) {
        discard;
    }
    let clip = vec4f(dir * hit.z, 1.0) * params.proj;
    return params.depth_map.x + clip.z / clip.w * params.depth_map.y;
}

@fragment
fn fs_fire(@builtin(position) pos: vec4f) -> @location(0) vec4f {
    let p = vec2i(pos.xy);
    let uv = (vec2f(p) + 0.5 - params.viewport.xy) / params.viewport.zw;
    let r4 = vec4f(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.5, 1.0) * params.inv_proj;
    let dir = normalize(r4.xyz / r4.w);
    let c4 = view_pos(p);
    let scene_dist = select(1e9, length(c4.xyz), c4.w != 0.0);
    let base = relight.fire_pos.xyz;
    let up = relight.fire_up.xyz;
    let s = relight.fire_info.x;
    let t = relight.fire_info.z;
    let flick = relight.fire_info.w;
    var col = vec3f(0.0);
    if (relight.beacon_pos.w > 0.0) {
        col += beacon_air(dir, scene_dist);
    }
    if (relight.fire_pos.w == 0.0) {
        return vec4f(col, 1.0);
    }

    // Embers on the ground (and glowing log ends).
    if (c4.w != 0.0) {
        let g = fire_ground(c4.xyz);
        if (g.y > 0.0) {
            let rel = c4.xyz - base;
            let e = relight.fire_east.xyz;
            let q = vec2f(dot(rel, e), dot(rel, cross(up, e))) / s;
            let n = fire_noise(q * 9.0 + vec2f(t * 0.7, -t * 0.5));
            col += vec3f(1.0, 0.32, 0.06) * g.y * (0.25 + 0.75 * n * n) * flick * 0.9;
        }
    }

    // The flame sheet: faces the camera, upright.
    let hit = flame_hit(dir);
    if (hit.w != 0.0 && hit.z < scene_dist + 0.05 * s) {
        let f = flame_shape(hit.x, hit.y);
        let v = f.y;
        let inner = smoothstep(0.62, 0.5, f.z) * smoothstep(0.7, 0.35, v);
        let flame = mix(mix(vec3f(0.95, 0.22, 0.03), vec3f(1.0, 0.5, 0.08), 1.0 - v), vec3f(1.0, 0.85, 0.3), inner);
        col += flame * f.x * flick * 0.95;
        // Glow round the flame.
        let gd = length(vec2f(hit.x, (hit.y - 0.9) * 0.7));
        col += vec3f(1.0, 0.45, 0.12) * exp(-gd * 2.2) * 0.12 * flick;
    }
    return vec4f(col, 1.0);
}


// Multiplied into the solid scene at up to twice its brightness (the blend doubles: source x destination x 2).
@fragment
fn fs_relight(@builtin(position) pos: vec4f) -> @location(0) vec4f {
    return vec4f(clamp(light_at(vec2i(pos.xy)) * 0.5, vec3f(0.0), vec3f(1.0)), 1.0);
}

// Debug view: the light alone (white = the texture as drawn, brighter clips).
@fragment
fn fs_relight_view(@builtin(position) pos: vec4f) -> @location(0) vec4f {
    return vec4f(clamp(light_at(vec2i(pos.xy)) * 0.5, vec3f(0.0), vec3f(1.0)), 1.0);
}

@fragment
fn fs_tint(@builtin(position) pos: vec4f) -> @location(0) vec4f {
    _ = params.misc;
    return vec4f(0.35, 0.55, 1.0, 1.0);
}

@fragment
fn fs_depth(@builtin(position) pos: vec4f) -> @location(0) vec4f {
    let c = view_pos(vec2i(pos.xy));
    if (c.w == 0.0) {
        return vec4f(0.0, 0.0, 0.0, 1.0);
    }
    let g = exp(-abs(c.z) / params.misc.y);
    return vec4f(g, g, g, 1.0);
}
)""";

enum class Kind { Occlusion, BlurH, BlurV, Apply, AoView, Tint, Depth, Ink, InkView, Relight, RelightView, Fire, Count };

struct Pipelines {
  uint32_t samples = 0;
  wgpu::TextureFormat format = wgpu::TextureFormat::Undefined;
  std::array<wgpu::RenderPipeline, static_cast<size_t>(Kind::Count)> pipelines;
  wgpu::RenderPipeline fireDepth;  // the flame's middle into the scene's depth (no colour)
};
Pipelines g_pipelines;
wgpu::Buffer g_params;
wgpu::Buffer g_relightParams;
// The occlusion at half the EFB's size, and the blur's other half.
std::array<webgpu::TextureWithSampler, 2> g_aoTargets;

constexpr wgpu::TextureFormat kAoFormat = wgpu::TextureFormat::RG16Float;

void build_pipelines(wgpu::TextureFormat format, uint32_t samples) {
  if (g_pipelines.samples == samples && g_pipelines.format == format) {
    return;
  }
  const std::string code = std::string(samples > 1 ? "alias EfbDepth = texture_depth_multisampled_2d;\n"
                                                         "alias EfbNormal = texture_multisampled_2d<f32>;\n"
                                                   : "alias EfbDepth = texture_depth_2d;\n"
                                                     "alias EfbNormal = texture_2d<f32>;\n") +
                           kStageWgsl;
  wgpu::ShaderSourceWGSL wgsl{};
  wgsl.code = code.c_str();
  const wgpu::ShaderModuleDescriptor moduleDescriptor{.nextInChain = &wgsl, .label = "Scene stage"};
  const auto module = g_device.CreateShaderModule(&moduleDescriptor);
  const wgpu::BlendState multiply{
      .color = {.operation = wgpu::BlendOperation::Add,
                .srcFactor = wgpu::BlendFactor::Dst,
                .dstFactor = wgpu::BlendFactor::Zero},
      .alpha = {.operation = wgpu::BlendOperation::Add,
                .srcFactor = wgpu::BlendFactor::Zero,
                .dstFactor = wgpu::BlendFactor::One},
  };
  // source x destination x 2: the relighting can brighten up to twice what was drawn.
  const wgpu::BlendState multiply2x{
      .color = {.operation = wgpu::BlendOperation::Add,
                .srcFactor = wgpu::BlendFactor::Dst,
                .dstFactor = wgpu::BlendFactor::Src},
      .alpha = {.operation = wgpu::BlendOperation::Add,
                .srcFactor = wgpu::BlendFactor::Zero,
                .dstFactor = wgpu::BlendFactor::One},
  };
  // Added light (the campfire's flame and embers).
  const wgpu::BlendState additive{
      .color = {.operation = wgpu::BlendOperation::Add,
                .srcFactor = wgpu::BlendFactor::One,
                .dstFactor = wgpu::BlendFactor::One},
      .alpha = {.operation = wgpu::BlendOperation::Add,
                .srcFactor = wgpu::BlendFactor::Zero,
                .dstFactor = wgpu::BlendFactor::One},
  };
  const auto make = [&](const char* entry, bool efb, bool multiplies, bool doubles = false, bool adds = false) {
    // Over the EFB: its format and sample count, and never its alpha (the game blends with it).
    const wgpu::ColorTargetState target{
        .format = efb ? format : kAoFormat,
        .blend = adds ? &additive : doubles ? &multiply2x : multiplies ? &multiply : nullptr,
        .writeMask = efb ? wgpu::ColorWriteMask::Red | wgpu::ColorWriteMask::Green | wgpu::ColorWriteMask::Blue
                         : wgpu::ColorWriteMask::All,
    };
    const wgpu::FragmentState fragment{.module = module, .entryPoint = entry, .targetCount = 1, .targets = &target};
    const wgpu::RenderPipelineDescriptor descriptor{
        .label = entry,
        .vertex = {.module = module, .entryPoint = "vs_main"},
        .primitive = {.topology = wgpu::PrimitiveTopology::TriangleList},
        .multisample = {.count = efb ? samples : 1},
        .fragment = &fragment,
    };
    return g_device.CreateRenderPipeline(&descriptor);
  };
  auto& p = g_pipelines.pipelines;
  p[static_cast<size_t>(Kind::Occlusion)] = make("fs_ao", false, false);
  p[static_cast<size_t>(Kind::BlurH)] = make("fs_blur_h", false, false);
  p[static_cast<size_t>(Kind::BlurV)] = make("fs_blur_v", false, false);
  p[static_cast<size_t>(Kind::Apply)] = make("fs_apply", true, true);
  p[static_cast<size_t>(Kind::AoView)] = make("fs_ao_view", true, false);
  p[static_cast<size_t>(Kind::Tint)] = make("fs_tint", true, true);
  p[static_cast<size_t>(Kind::Depth)] = make("fs_depth", true, false);
  p[static_cast<size_t>(Kind::Ink)] = make("fs_ink", true, true);
  p[static_cast<size_t>(Kind::InkView)] = make("fs_ink_view", true, false);
  p[static_cast<size_t>(Kind::Relight)] = make("fs_relight", true, true, true);
  p[static_cast<size_t>(Kind::RelightView)] = make("fs_relight_view", true, false);
  p[static_cast<size_t>(Kind::Fire)] = make("fs_fire", true, false, false, true);
  {
    const wgpu::FragmentState fragment{.module = module, .entryPoint = "fs_fire_depth", .targetCount = 0};
    const wgpu::DepthStencilState depthStencil{
        .format = webgpu::g_graphicsConfig.depthFormat,
        .depthWriteEnabled = true,
        .depthCompare = gx::UseReversedZ ? wgpu::CompareFunction::GreaterEqual : wgpu::CompareFunction::LessEqual,
    };
    const wgpu::RenderPipelineDescriptor descriptor{
        .label = "fs_fire_depth",
        .vertex = {.module = module, .entryPoint = "vs_main"},
        .primitive = {.topology = wgpu::PrimitiveTopology::TriangleList},
        .depthStencil = &depthStencil,
        .multisample = {.count = samples},
        .fragment = &fragment,
    };
    g_pipelines.fireDepth = g_device.CreateRenderPipeline(&descriptor);
  }
  g_pipelines.samples = samples;
  g_pipelines.format = format;
}

void prepare_ao_targets(uint32_t width, uint32_t height) {
  for (auto& target : g_aoTargets) {
    if (target.texture && target.size.width == width && target.size.height == height) {
      continue;
    }
    const wgpu::TextureDescriptor descriptor{
        .label = "Scene stage occlusion",
        .usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding,
        .size = {width, height, 1},
        .format = kAoFormat,
    };
    target.texture = g_device.CreateTexture(&descriptor);
    target.view = target.texture.CreateView();
    target.size = descriptor.size;
    target.format = kAoFormat;
  }
}

// One full-screen triangle with `kind`'s pipeline into `target` (`size`). Only the bindings the pass reads are bound
// (the pipelines' layouts are derived from what each entry point uses).
void draw(const wgpu::CommandEncoder& encoder, Kind kind, const wgpu::TextureView& target, wgpu::Extent3D size,
          const wgpu::TextureView* depth, const wgpu::TextureView* ao) {
  const auto& pipeline = g_pipelines.pipelines[static_cast<size_t>(kind)];
  std::vector<wgpu::BindGroupEntry> entries{
      wgpu::BindGroupEntry{.binding = 0, .buffer = g_params, .size = sizeof(Params)},
  };
  if (depth != nullptr)
    entries.push_back(wgpu::BindGroupEntry{.binding = 1, .textureView = *depth});
  if (ao != nullptr)
    entries.push_back(wgpu::BindGroupEntry{.binding = 2, .textureView = *ao});
  if (kind == Kind::Relight || kind == Kind::RelightView || kind == Kind::Fire) {
    entries.push_back(wgpu::BindGroupEntry{.binding = 3, .buffer = g_relightParams, .size = sizeof(RelightParams)});
  }
  if (kind == Kind::Relight || kind == Kind::RelightView) {  // the flame doesn't read the moon's shadow map
    entries.push_back(wgpu::BindGroupEntry{.binding = 4, .textureView = g_shadowTargets.depth});
    for (uint32_t k = 0; k < kMaxLampShadows; ++k)
      entries.push_back(wgpu::BindGroupEntry{.binding = 5 + k, .textureView = g_lampShadowTargets.depth[k]});
    entries.push_back(wgpu::BindGroupEntry{.binding = 9, .textureView = normal_target(size, g_pipelines.samples)});
  }
  const wgpu::BindGroupDescriptor bindGroupDescriptor{
      .layout = pipeline.GetBindGroupLayout(0),
      .entryCount = entries.size(),
      .entries = entries.data(),
  };
  const auto bindGroup = g_device.CreateBindGroup(&bindGroupDescriptor);
  const wgpu::RenderPassColorAttachment attachment{
      .view = target,
      .loadOp = wgpu::LoadOp::Load,
      .storeOp = wgpu::StoreOp::Store,
  };
  const wgpu::RenderPassDescriptor passDescriptor{
      .label = "Scene stage",
      .colorAttachmentCount = 1,
      .colorAttachments = &attachment,
  };
  const auto pass = encoder.BeginRenderPass(&passDescriptor);
  pass.SetViewport(0.f, 0.f, static_cast<float>(size.width), static_cast<float>(size.height), 0.f, 1.f);
  pass.SetPipeline(pipeline);
  pass.SetBindGroup(0, bindGroup);
  pass.Draw(3);
  pass.End();
}

// The flame's middle into `depth` (the scene's depth buffer), tested against what is there.
void draw_fire_depth(const wgpu::CommandEncoder& encoder, const wgpu::TextureView& depth, wgpu::Extent3D size) {
  const auto& pipeline = g_pipelines.fireDepth;
  const std::array entries{
      wgpu::BindGroupEntry{.binding = 0, .buffer = g_params, .size = sizeof(Params)},
      wgpu::BindGroupEntry{.binding = 3, .buffer = g_relightParams, .size = sizeof(RelightParams)},
  };
  const wgpu::BindGroupDescriptor bindGroupDescriptor{
      .layout = pipeline.GetBindGroupLayout(0), .entryCount = entries.size(), .entries = entries.data()};
  const auto bindGroup = g_device.CreateBindGroup(&bindGroupDescriptor);
  const wgpu::RenderPassDepthStencilAttachment depthAttachment{
      .view = depth,
      .depthLoadOp = wgpu::LoadOp::Load,
      .depthStoreOp = wgpu::StoreOp::Store,
  };
  const wgpu::RenderPassDescriptor passDescriptor{
      .label = "Reimagined flame depth",
      .colorAttachmentCount = 0,
      .depthStencilAttachment = &depthAttachment,
  };
  const auto pass = encoder.BeginRenderPass(&passDescriptor);
  pass.SetViewport(0.f, 0.f, static_cast<float>(size.width), static_cast<float>(size.height), 0.f, 1.f);
  pass.SetPipeline(pipeline);
  pass.SetBindGroup(0, bindGroup);
  pass.Draw(3);
  pass.End();
}

// The inverse of a 4x4 matrix, from its cofactors: inverse[r][c] = cofactor[c][r] / determinant (any layout: the inverse
// of the transpose is the transpose of the inverse); nothing if it has none.
std::optional<Mat4x4<float>> inverse(const Mat4x4<float>& matrix) {
  const std::array rows{&matrix.m0, &matrix.m1, &matrix.m2, &matrix.m3};
  const auto at = [&rows](size_t row, size_t column) { return rows[row]->m[column]; };
  // The three rows or columns left when one is taken out.
  const auto others = [](size_t skipped) {
    std::array<size_t, 3> left{};
    for (size_t i = 0, n = 0; i < 4; ++i) {
      if (i != skipped)
        left[n++] = i;
    }
    return left;
  };
  // The determinant of what is left without this row and column, expanded along its first row, signed by position.
  const auto cofactor = [&](size_t row, size_t column) {
    const auto r = others(row);
    const auto c = others(column);
    const auto lower2x2 = [&](size_t a, size_t b) {
      return at(r[1], c[a]) * at(r[2], c[b]) - at(r[1], c[b]) * at(r[2], c[a]);
    };
    const float minor = at(r[0], c[0]) * lower2x2(1, 2) - at(r[0], c[1]) * lower2x2(0, 2) + at(r[0], c[2]) * lower2x2(0, 1);
    return (row + column) % 2 == 0 ? minor : -minor;
  };
  float det = 0.f;
  for (size_t column = 0; column < 4; ++column)
    det += at(0, column) * cofactor(0, column);
  if (!std::isfinite(det) || std::fabs(det) < 1e-20f) {
    return std::nullopt;
  }
  Mat4x4<float> out{};
  const std::array outRows{&out.m0, &out.m1, &out.m2, &out.m3};
  for (size_t row = 0; row < 4; ++row) {
    for (size_t column = 0; column < 4; ++column)
      outRows[row]->m[column] = cofactor(column, row) / det;
  }
  return out;
}
} // namespace

bool relighting() noexcept { return g_relightOn.load(std::memory_order_relaxed) && relight_scene().loaded; }

int relight_state() noexcept {
  if (!relight_scene().loaded) return -1;
  return g_relightOn.load(std::memory_order_relaxed) ? 1 : 0;
}

void set_relight_file(const std::string& path) noexcept {
  {
    std::lock_guard lock(g_relightPathMutex);
    g_relightPath = path;
    g_relightPathSet = true;
  }
  g_relightScene.store(scene_for_chosen_file(false), std::memory_order_release);
  g_relightGeneration.fetch_add(1, std::memory_order_relaxed);
}

void set_relight(int mode) noexcept {
  if (mode == 2) {
    g_relightScene.store(scene_for_chosen_file(true), std::memory_order_release);
  } else {
    g_relightOn.store(mode != 0, std::memory_order_relaxed);
  }
  g_relightGeneration.fetch_add(1, std::memory_order_relaxed);
}

void set_relight_quality(int quality) noexcept {
  quality = std::clamp(quality, 0, 2);
  if (g_relightQuality.exchange(quality, std::memory_order_relaxed) == quality) return;
  g_relightScene.store(scene_for_chosen_file(false), std::memory_order_release);
  g_relightGeneration.fetch_add(1, std::memory_order_relaxed);
}

int relight_quality() noexcept { return g_relightQuality.load(std::memory_order_relaxed); }

unsigned relight_generation() noexcept { return g_relightGeneration.load(std::memory_order_relaxed); }

uint8_t emissive_strength(const std::string& key) noexcept {
  if (key.empty()) return 0;
  const auto& emissive = relight_scene().emissive;
  const auto it = emissive.find(key);
  return it == emissive.end() ? 0 : static_cast<uint8_t>(std::lround(it->second[0] * 255.f));
}

uint8_t emissive_halo(const std::string& key) noexcept {
  if (key.empty()) return 0;
  const auto& emissive = relight_scene().emissive;
  const auto it = emissive.find(key);
  return it == emissive.end() ? 0 : static_cast<uint8_t>(std::lround(it->second[1] * 255.f));
}

std::array<uint8_t, 3> emissive_tint(const std::string& key) noexcept {
  if (key.empty()) return {};
  const auto& emissive = relight_scene().emissive;
  const auto it = emissive.find(key);
  if (it == emissive.end()) return {};
  return {static_cast<uint8_t>(std::lround(it->second[2] * 255.f)),
          static_cast<uint8_t>(std::lround(it->second[3] * 255.f)),
          static_cast<uint8_t>(std::lround(it->second[4] * 255.f))};
}

bool is_warm_glow_texture(const std::string& key) noexcept {
  return !key.empty() && relight_scene().warmGlow.contains(key);
}

bool is_unlit_texture(const std::string& key) noexcept {
  const auto& unlit = relight_scene().unlit;
  return !key.empty() && unlit.contains(key);
}

constexpr char kSkyWgsl[] = R"WGSL(
struct Sky {
    rot0: vec4f,       // view direction to world: world.x = dot(rot0.xyz, v), ...
    rot1: vec4f,
    rot2: vec4f,
    proj: vec4f,       // 1/P00, 1/P11, P02, P12
    viewport: vec4f,   // left, top, width, height (EFB pixels)
    zenith: vec4f,
    horizon: vec4f,
    moon_dir: vec4f,   // toward the moon; w = angular radius (radians), 0 = no moon
    moon_color: vec4f, // the disc; w = star density
    mountains: vec4f,  // lowest, highest ridge (radians), on, seed
    mountain_color: vec4f,
};
@group(0) @binding(0) var<uniform> sky: Sky;
@group(0) @binding(1) var moon_tex: texture_2d<f32>;
@group(0) @binding(2) var moon_sampler: sampler;

@vertex
fn vs_main(@builtin(vertex_index) i: u32) -> @builtin(position) vec4f {
    let uv = vec2f(f32((i << 1u) & 2u), f32(i & 2u));
    return vec4f(uv * 2.0 - 1.0, 0.0, 1.0);
}

fn hash3(p: vec3f) -> f32 {
    return fract(sin(dot(p, vec3f(127.1, 311.7, 74.7))) * 43758.5453);
}
fn hash2(p: vec2f) -> f32 {
    return fract(sin(dot(p, vec2f(127.1, 311.7))) * 43758.5453);
}
fn noise2(p: vec2f) -> f32 {
    let i = floor(p);
    let f = p - i;
    let u = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash2(i), hash2(i + vec2f(1.0, 0.0)), u.x),
               mix(hash2(i + vec2f(0.0, 1.0)), hash2(i + vec2f(1.0, 1.0)), u.x), u.y);
}
fn far_height(az: f32, lo: f32, hi: f32, seed: f32) -> f32 {
    return lo + (hi - lo) * ridge(vec2f(cos(az), sin(az)) * 3.0 + vec2f(seed, 1.7));
}
fn near_height(az: f32, lo: f32, hi: f32, seed: f32) -> f32 {
    return lo * 0.6 + (hi - lo) * 0.55 * ridge(vec2f(cos(az), sin(az)) * 5.0 + vec2f(9.1, seed));
}
fn ridge(p: vec2f) -> f32 {  // 0..1, peaky
    let n = 0.55 * noise2(p) + 0.3 * noise2(p * 2.3 + 5.2) + 0.15 * noise2(p * 5.1 + 1.3);
    return clamp((1.0 - abs(n * 2.0 - 1.0)) * 1.25 - 0.2, 0.0, 1.0);
}
fn fbm2(p: vec2f) -> f32 {
    return 0.5 * noise2(p) + 0.25 * noise2(p * 2.03 + 1.7) + 0.125 * noise2(p * 4.01 + 3.1) + 0.0625 * noise2(p * 8.1);
}

@fragment
fn fs_sky(@builtin(position) pos: vec4f) -> @location(0) vec4f {
    let ndc = vec2f((pos.x - sky.viewport.x) / sky.viewport.z * 2.0 - 1.0,
                    1.0 - (pos.y - sky.viewport.y) / sky.viewport.w * 2.0);
    let v = vec3f((ndc.x + sky.proj.z) * sky.proj.x, (ndc.y + sky.proj.w) * sky.proj.y, -1.0);
    let d = normalize(vec3f(dot(sky.rot0.xyz, v), dot(sky.rot1.xyz, v), dot(sky.rot2.xyz, v)));
    let h = d.y;

    // Horizon to zenith.
    var col = mix(sky.horizon.rgb, sky.zenith.rgb, smoothstep(-0.02, 0.65, h));
    col *= select(1.0, 0.75, h < 0.0);

    // Stars: one possible star per cell of a fine grid on the sphere's directions.
    let density = sky.moon_color.w;
    let sp = d * 260.0;
    let cell = floor(sp);
    let pick = hash3(cell);
    if (pick > 1.0 - density) {
        let jitter = vec3f(hash3(cell + 1.3), hash3(cell + 7.1), hash3(cell + 3.7));
        let star = cell + 0.25 + 0.5 * jitter;
        let size = 0.18 + 0.22 * hash3(cell + 11.0);
        let bright = 0.35 + 0.65 * hash3(cell + 5.0);
        let s = (1.0 - smoothstep(0.0, size, length(sp - star))) * bright * smoothstep(0.03, 0.3, h);
        col += vec3f(0.85, 0.9, 1.0) * s;
    }


    // Mountains: two ranges of ridges round the horizon (the nearer lower and darker), over the stars, under the moon.
    if (sky.mountains.z > 0.0) {
        let az = atan2(d.x, d.z);
        let el = asin(clamp(h, -1.0, 1.0));
        let lo = sky.mountains.x;
        let hi = sky.mountains.y;
        let seed = sky.mountains.w;
        let far_ridge = far_height(az, lo, hi, seed);
        let near_ridge = near_height(az, lo, hi, seed);
        // Which way the slope faces against the moon's side of the sky: lit faces lighter, the others darker.
        let moon_az = atan2(sky.moon_dir.x, sky.moon_dir.z);
        let side = sign(sin(moon_az - az));
        // Faces: the slope of the ridge over a wide window, sampled a little to the side with height (the spine
        // running down from each peak wanders), so whole faces are lit or dark rather than thin stripes.
        let wob = (noise2(vec2f(az * 40.0, el * 60.0)) - 0.5) * 0.02;
        let fa = az + wob;
        let far_slope = far_height(fa + 0.02, lo, hi, seed) - far_height(fa - 0.02, lo, hi, seed);
        let near_slope = near_height(fa + 0.02, lo, hi, seed) - near_height(fa - 0.02, lo, hi, seed);
        let far_depth = clamp((far_ridge - el) / max(far_ridge, 1e-3), 0.0, 1.0);
        let near_depth = clamp((near_ridge - el) / max(near_ridge, 1e-3), 0.0, 1.0);
        let far_lit = mix(smoothstep(-0.004, 0.004, -far_slope * side), 0.5, far_depth * 0.7);
        let near_lit = mix(smoothstep(-0.004, 0.004, -near_slope * side), 0.5, near_depth * 0.7);
        // Gullies: faint streaks down the faces.
        let gully = noise2(vec2f(az * 90.0, el * 14.0)) * 0.6 + noise2(vec2f(az * 210.0, el * 30.0)) * 0.4;
        // The far range: shaded faces, gullies, snow above a jagged snowline, hazier toward its foot.
        var far_col = sky.mountain_color.rgb * mix(0.72, 1.2, far_lit) * (0.86 + 0.14 * gully);
        let snowline = lo + 0.8 * (hi - lo) + (noise2(vec2f(az * 30.0, 1.3)) - 0.5) * 0.25 * (hi - lo)
                     - (gully - 0.5) * 0.12 * (hi - lo);
        let snow = smoothstep(snowline - 0.0015, snowline + 0.0015, el);
        let snow_col = mix(sky.mountain_color.rgb, vec3f(0.44, 0.52, 0.6), 0.7) * mix(0.68, 1.1, far_lit);
        far_col = mix(far_col, snow_col, snow);
        far_col = mix(far_col, sky.horizon.rgb, 0.3 * (1.0 - smoothstep(0.0, far_ridge, el)));
        // Soft edges (a fraction of a degree).
        let far_cover = 1.0 - smoothstep(far_ridge - 0.004, far_ridge, el);
        col = mix(col, far_col, far_cover);
        let near_col = sky.mountain_color.rgb * 0.62 * mix(0.75, 1.2, near_lit) * (0.88 + 0.12 * gully);
        let near_cover = 1.0 - smoothstep(near_ridge - 0.004, near_ridge, el);
        col = mix(col, near_col, near_cover);
    }

    // The moon: a disc with soft limb darkening and darker patches, and its glow.
    let r = sky.moon_dir.w;
    if (r > 0.0) {
        let m = sky.moon_dir.xyz;
        let c = clamp(dot(d, m), -1.0, 1.0);
        let angle = acos(c);
        let halo = exp(-max(angle - r, 0.0) / (r * 2.0)) * 0.30 + exp(-angle / 0.30) * 0.07;
        col += sky.moon_color.rgb * vec3f(0.75, 0.82, 1.0) * halo;
        if (angle < r * 1.5) {
            let t1 = normalize(cross(select(vec3f(0.0, 1.0, 0.0), vec3f(1.0, 0.0, 0.0), abs(m.y) > 0.99), m));
            let t2 = cross(m, t1);
            let q = vec2f(dot(d, t1), dot(d, t2)) / sin(r);
            let limb = sqrt(max(1.0 - dot(q, q), 0.0));
            if (sky.zenith.w > 0.5) {
                // The moon's picture over the disc's square: texture up = sky up, right = the viewer's right.
                let uv = vec2f(0.5 - q.x * 0.5, 0.5 - q.y * 0.5);
                if (all(uv >= vec2f(0.0)) && all(uv <= vec2f(1.0))) {
                    let t = textureSampleLevel(moon_tex, moon_sampler, uv, 0.0);
                    col = mix(col, t.rgb * sky.moon_color.rgb, t.a);
                }
            } else {
                let patches = smoothstep(0.42, 0.66, fbm2(q * 2.6 + vec2f(4.0, 9.0)));
                let shade = (0.78 + 0.22 * limb) * (1.0 - 0.22 * patches);
                let disc = 1.0 - smoothstep(r * 0.94, r, angle);
                col = mix(col, sky.moon_color.rgb * shade, disc);
            }
        }
    }
    return vec4f(clamp(col, vec3f(0.0), vec3f(1.0)), 1.0);
}
)WGSL";

struct SkyParams {
  std::array<std::array<float, 4>, 11> v;
};
struct SkyPipelines {
  wgpu::RenderPipeline pipeline;
  uint32_t samples = 0;
  bool motion = false;
  wgpu::TextureFormat format = wgpu::TextureFormat::Undefined;
};
SkyPipelines g_sky;
wgpu::Buffer g_skyParams;
wgpu::Sampler g_skySampler;
wgpu::Texture g_skyNoMoon;  // 1x1 stand-in when the moon has no picture
wgpu::TextureView g_skyNoMoonView;

bool is_hidden_texture(const std::string& key) noexcept {
  const auto& hidden = relight_scene().hidden;
  return !key.empty() && hidden.contains(key);
}

uint8_t relight_deblue() noexcept {
  return static_cast<uint8_t>(std::lround(relight_scene().deblue * 255.f));
}

bool is_spin_texture(const std::string& key) noexcept {
  const auto& spin = relight_scene().spin;
  return !key.empty() && spin.contains(key);
}

bool spin_angle(const float* m, float projX, float projY, float& angle) noexcept {
  // The world matrix most drawn with so far this frame (the static world comes before the pickups), else the camera's.
  const MatrixVote* best = nullptr;
  for (size_t i = 0; i < g_voteCount; ++i)
    if (best == nullptr || g_votes[i].n > best->n) best = &g_votes[i];
  const float* v = best != nullptr ? best->m.data() : (g_camera.hasView ? g_camera.view.data() : nullptr);
  if (v == nullptr) return false;
  // Only a model standing upright in the level, seen by its camera: its up axis (the model view's second column)
  // turned back to the world must be the world's up. A model drawn with a camera of its own (the HUD's snack counter)
  // isn't, and its "place in the world" would move with the level's camera: it keeps the game's own turn.
  const float up[3] = {m[1], m[5], m[9]};
  const float len = std::sqrt(up[0] * up[0] + up[1] * up[1] + up[2] * up[2]);
  if (len < 1e-6f || (v[1] * up[0] + v[5] * up[1] + v[9] * up[2]) / len < 0.995f) return false;
  if (best != nullptr && (std::abs(projX - best->projX) > 0.01f * std::abs(best->projX) ||
                          std::abs(projY - best->projY) > 0.01f * std::abs(best->projY)))
    return false;  // drawn with another camera's lens
  // world = R^T (view - T), rows of R at 0, 4, 8; T at 3, 7, 11. Only x and z: pickups bob up and down.
  const float d[3] = {m[3] - v[3], m[7] - v[7], m[11] - v[11]};
  const float wx = v[0] * d[0] + v[4] * d[1] + v[8] * d[2];
  const float wz = v[2] * d[0] + v[6] * d[1] + v[10] * d[2];
  uint32_t h = static_cast<uint32_t>(std::lround(wx * 20.f)) * 0x9E3779B1u ^
               static_cast<uint32_t>(std::lround(wz * 20.f)) * 0x85EBCA77u;
  h ^= h >> 15;
  h *= 0x2C1B3C6Du;
  h ^= h >> 13;
  angle = static_cast<float>(h & 0xFFFFu) / 65536.f * 6.2831853f;
  return true;
}

// ----- "lampfind": the posts a texture is drawn on (dev tool). Every vertex seen with the texture, in world space, once
// each (to the millimetre). At the report, vertices less than kFindLink apart horizontally are one thing; the tall ones
// with enough vertices are posts.
namespace {
constexpr float kFindLink = 0.5f;
constexpr float kFindPostMinHeight = 2.5f;
constexpr size_t kFindPostMinVertices = 8;
std::mutex g_findMutex;
std::atomic_bool g_finding{false};
std::string g_findKey;
std::vector<std::array<float, 3>> g_foundPoints;
std::unordered_set<uint64_t> g_foundCells;
}  // namespace

void set_find_texture(const std::string& key) noexcept {
  std::lock_guard lock(g_findMutex);
  g_findKey = key;
  g_foundPoints.clear();
  g_foundCells.clear();
  g_finding.store(!key.empty(), std::memory_order_relaxed);
}

bool finding_texture() noexcept { return g_finding.load(std::memory_order_relaxed); }

bool is_find_texture(const std::string& key) noexcept {
  std::lock_guard lock(g_findMutex);
  return !key.empty() && key == g_findKey;
}

void note_found_positions(const float* p, size_t count) noexcept {
  // View space back to the world with the frame's world matrix (as spin_angle): world = R^T (view - T).
  const MatrixVote* best = nullptr;
  for (size_t i = 0; i < g_voteCount; ++i)
    if (best == nullptr || g_votes[i].n > best->n) best = &g_votes[i];
  const float* v = best != nullptr ? best->m.data() : (g_camera.hasView ? g_camera.view.data() : nullptr);
  if (v == nullptr) return;
  std::lock_guard lock(g_findMutex);
  for (size_t i = 0; i < count; ++i, p += 3) {
    const float d[3] = {p[0] - v[3], p[1] - v[7], p[2] - v[11]};
    const std::array<float, 3> w{v[0] * d[0] + v[4] * d[1] + v[8] * d[2], v[1] * d[0] + v[5] * d[1] + v[9] * d[2],
                                 v[2] * d[0] + v[6] * d[1] + v[10] * d[2]};
    const uint64_t cell = (static_cast<uint64_t>(std::llround(w[0] * 1000.0) & 0x1FFFFF) << 42) |
                          (static_cast<uint64_t>(std::llround(w[1] * 1000.0) & 0x1FFFFF) << 21) |
                          static_cast<uint64_t>(std::llround(w[2] * 1000.0) & 0x1FFFFF);
    if (g_foundCells.insert(cell).second) g_foundPoints.push_back(w);
  }
}

std::string found_posts_report() noexcept {
  std::lock_guard lock(g_findMutex);
  const auto& pts = g_foundPoints;
  // Join vertices less than kFindLink apart (horizontally), through a grid of kFindLink cells.
  std::vector<size_t> parent(pts.size());
  for (size_t i = 0; i < pts.size(); ++i) parent[i] = i;
  const auto root = [&](size_t i) {
    while (parent[i] != i) i = parent[i] = parent[parent[i]];
    return i;
  };
  const auto key = [](int64_t gx, int64_t gz) { return static_cast<uint64_t>(gx) * 0x9E3779B97F4A7C15ull ^ static_cast<uint64_t>(gz); };
  std::unordered_map<uint64_t, std::vector<size_t>> grid;
  for (size_t i = 0; i < pts.size(); ++i)
    grid[key(static_cast<int64_t>(std::floor(pts[i][0] / kFindLink)), static_cast<int64_t>(std::floor(pts[i][2] / kFindLink)))]
        .push_back(i);
  for (size_t i = 0; i < pts.size(); ++i) {
    const int64_t gx = static_cast<int64_t>(std::floor(pts[i][0] / kFindLink));
    const int64_t gz = static_cast<int64_t>(std::floor(pts[i][2] / kFindLink));
    for (int64_t dx = -1; dx <= 1; ++dx)
      for (int64_t dz = -1; dz <= 1; ++dz) {
        const auto it = grid.find(key(gx + dx, gz + dz));
        if (it == grid.end()) continue;
        for (const size_t j : it->second) {
          const float ex = pts[i][0] - pts[j][0], ez = pts[i][2] - pts[j][2];
          if (ex * ex + ez * ez < kFindLink * kFindLink) parent[root(i)] = root(j);
        }
      }
  }
  std::unordered_map<size_t, std::vector<size_t>> groups;
  for (size_t i = 0; i < pts.size(); ++i) groups[root(i)].push_back(i);
  std::string posts, others;
  char line[200];
  for (const auto& [r, members] : groups) {
    float lo = 1e30f, hi = -1e30f;
    for (const size_t i : members) lo = std::min(lo, pts[i][1]), hi = std::max(hi, pts[i][1]);
    // The foot: the middle of the box around the vertices in its lowest 0.15 units; the head: of those in its top
    // unit. The box, not the average: the old post's mesh has more vertices on one side, which pulls an average
    // up to 0.15 off its centre.
    float fmin[2] = {1e30f, 1e30f}, fmax[2] = {-1e30f, -1e30f}, hmin[2] = {1e30f, 1e30f}, hmax[2] = {-1e30f, -1e30f};
    for (const size_t i : members) {
      for (int k = 0; k < 2; ++k) {
        const float v = pts[i][k * 2];
        if (pts[i][1] < lo + 0.15f) fmin[k] = std::min(fmin[k], v), fmax[k] = std::max(fmax[k], v);
        if (pts[i][1] > hi - 1.f) hmin[k] = std::min(hmin[k], v), hmax[k] = std::max(hmax[k], v);
      }
    }
    const float foot[2] = {(fmin[0] + fmax[0]) * 0.5f, (fmin[1] + fmax[1]) * 0.5f};
    const float head[2] = {(hmin[0] + hmax[0]) * 0.5f, (hmin[1] + hmax[1]) * 0.5f};
    if (hi - lo >= kFindPostMinHeight && members.size() >= kFindPostMinVertices) {
      std::snprintf(line, sizeof line, "lamp %.3f %.3f %.3f   # height %.2f, head off by %+.2f %+.2f, %zu vertices\n",
                    foot[0], lo, foot[1], hi - lo, head[0] - foot[0], head[1] - foot[1], members.size());
      posts += line;
    } else {
      std::snprintf(line, sizeof line, "# not a post: %.2f %.2f %.2f, %.2f tall, %zu vertices\n", foot[0], lo, foot[1],
                    hi - lo, members.size());
      others += line;
    }
  }
  return posts + others;
}
bool is_opaque_texture(const std::string& key) noexcept {
  const auto& opaque = relight_scene().opaque;
  return !key.empty() && opaque.contains(key);
}
bool is_glass_texture(const std::string& key) noexcept {
  const auto& glass = relight_scene().glass;
  return !key.empty() && glass.contains(key);
}
bool fuzz_texture(const std::string& key, float& height, int& layers, bool& green) noexcept {
  if (key.empty()) return false;
  const auto& scene = relight_scene();
  const auto& fuzz = scene.fuzz;
  const auto it = fuzz.find(key);
  if (it == fuzz.end() || scene.fuzzLayers <= 0.f) return false;
  height = it->second.height;
  layers = std::clamp(static_cast<int>(std::lround(it->second.layers * scene.fuzzLayers)), 2, 32);
  green = it->second.green;
  return true;
}

bool wanted() noexcept {
  return g_viewMode.load(std::memory_order_relaxed) != 0 || g_aoStrength.load(std::memory_order_relaxed) > 0.f ||
         g_inkLevel.load(std::memory_order_relaxed) != 0 || bloom::wanted() || relighting();
}

void note_world_matrix(const float* matrix, float projX, float projY) noexcept {
  for (size_t i = 0; i < g_voteCount; ++i) {
    if (std::equal(matrix, matrix + 12, g_votes[i].m.begin())) {
      ++g_votes[i].n;
      return;
    }
  }
  if (g_voteCount < g_votes.size()) {
    auto& v = g_votes[g_voteCount++];
    std::copy(matrix, matrix + 12, v.m.begin());
    v.n = 1;
    v.projX = projX;
    v.projY = projY;
  }
}

void set_ink_outlines(int level) noexcept {
  g_inkLevel.store(level >= 0 && level <= 2 ? level : 0, std::memory_order_relaxed);
}
int ink_outlines() noexcept { return g_inkLevel.load(std::memory_order_relaxed); }

void plan_lamp_shadows() noexcept;

void begin_frame() noexcept {
  g_solidSurfaces.clear();
  g_voteCount = 0;
  g_shadowOffsets.clear();
  for (auto& o : g_lampShadowOffsets) o.clear();
  plan_lamp_shadows();
}

void note_shadow_uniform(size_t offset) noexcept { g_shadowOffsets.push_back(offset); }

uint32_t lamp_shadow_slots() noexcept {
  if (!relighting()) return 0;
  const auto& scene = relight_scene();
  return scene.lamps.empty() ? 0 : std::min<uint32_t>(scene.lampShadowCount, scene.lamps.size());
}

// The lamps nearest the view get shadow maps (lights flagged as shadowing, within the moon's shadow radius or 40).
// Each map redraws the whole solid scene, and every solid draw gets a uniform copy for each map being drawn, so the
// maps are kept: a lamp keeps its slot while it stays among the nearest, and the maps are redrawn in turns,
// kLampShadowRedraws a frame (a map is in its lamp's space, so it stays right for what doesn't move; what moves gets
// its lamp shadows that share of frames). A lamp new to a slot is drawn first and lights without shadows until it has
// been. Planned at the frame's start from the last frame's view, before the draws make their copies. Drawing all
// four every frame, with four copies of every draw even with no lamp near, made frames late now and then.
void plan_lamp_shadows() noexcept {
  constexpr uint32_t kLampShadowRedraws = 2;
  auto& p = g_lampSlots;
  const auto& scene = relight_scene();
  if (&scene != p.scene || g_lampShadowGeneration != p.generation) {  // new lights, or new (empty) maps
    p.light.fill(kNoLampLight);
    p.ready = 0;
    p.scene = &scene;
    p.generation = g_lampShadowGeneration;
  }
  p.due = 0;
  const uint32_t slots = lamp_shadow_slots();
  std::vector<std::pair<float, uint32_t>> nearby;
  if (g_camera.hasView && slots > 0) {
    const auto& v = g_camera.view;
    float eye[3];
    for (int i = 0; i < 3; ++i) eye[i] = -(v[0 + i] * v[3] + v[4 + i] * v[7] + v[8 + i] * v[11]);
    const float reach = scene.shadowRadius > 0.f ? scene.shadowRadius : 40.f;
    for (uint32_t i = 0; i < scene.lights.size(); ++i) {
      if (!scene.lights[i].shadow) continue;
      const float dx = scene.lights[i].pos[0] - eye[0], dz = scene.lights[i].pos[2] - eye[2];
      const float d2 = dx * dx + dz * dz;
      if (d2 <= reach * reach) nearby.emplace_back(d2, i);
    }
    std::sort(nearby.begin(), nearby.end());
  }
  const uint32_t count = std::min<uint32_t>(slots, nearby.size());
  const auto wanted = [&](uint32_t light) {
    for (uint32_t k = 0; k < count; ++k)
      if (nearby[k].second == light) return true;
    return false;
  };
  for (uint32_t k = 0; k < kMaxLampShadows; ++k) {  // free the slots whose lamps are no longer among the nearest
    if (p.light[k] != kNoLampLight && (k >= slots || !wanted(p.light[k]))) {
      p.light[k] = kNoLampLight;
      p.ready &= ~(1u << k);
    }
  }
  for (uint32_t n = 0; n < count; ++n) {  // and give the newly nearest ones free slots
    const uint32_t light = nearby[n].second;
    if (std::find(p.light.begin(), p.light.end(), light) != p.light.end()) continue;
    for (uint32_t k = 0; k < slots; ++k) {
      if (p.light[k] == kNoLampLight) {
        p.light[k] = light;
        p.ready &= ~(1u << k);
        break;
      }
    }
  }
  uint32_t drawn = 0;
  for (uint32_t k = 0; k < slots && drawn < kLampShadowRedraws; ++k) {  // new lamps first
    if (p.light[k] != kNoLampLight && !(p.ready & (1u << k))) p.due |= 1u << k, ++drawn;
  }
  for (uint32_t i = 0; i < slots && drawn < kLampShadowRedraws; ++i) {  // then the others in turn
    const uint32_t k = (p.turn + i) % slots;
    if (p.light[k] != kNoLampLight && !(p.due & (1u << k))) {
      p.due |= 1u << k, ++drawn;
      p.turn = (k + 1) % slots;
    }
  }
  p.ready |= p.due;  // drawn this frame, before the stage reads them
}

bool lamp_shadow_due(uint32_t slot) noexcept { return slot < kMaxLampShadows && (g_lampSlots.due & (1u << slot)); }

void note_lamp_shadow_uniform(uint32_t slot, size_t offset) noexcept {
  if (slot < kMaxLampShadows) g_lampShadowOffsets[slot].push_back(offset);
}

void write_shadow_uniforms(uint8_t* uniforms) noexcept {
  static constexpr std::array<float, 16> kNothing{};
  const auto& m = g_camera.hasShadow ? g_camera.shadow : kNothing;
  for (const size_t offset : g_shadowOffsets) std::memcpy(uniforms + offset, m.data(), sizeof(m));
  for (uint32_t k = 0; k < kMaxLampShadows; ++k) {
    const auto& l = k < g_camera.lampShadowCount ? g_camera.lampShadow[k] : kNothing;
    for (const size_t offset : g_lampShadowOffsets[k]) std::memcpy(uniforms + offset, l.data(), sizeof(l));
  }
}

void drop_shadow_uniforms() noexcept {
  g_shadowOffsets.clear();
  for (auto& o : g_lampShadowOffsets) o.clear();
}


// ---- Reimagined campfire props: logs in a teepee and a ring of rocks round the light file's fire, real geometry drawn
// into the scene's pass after the sky (depth written, so the game's draws hide them and the stage lights them).
constexpr char kPropsWgsl[] = R"WGSL(
struct Props {
    view0: vec4f,
    view1: vec4f,
    view2: vec4f,
    proj: mat4x4f,
    wind: vec4f,  // x: the stage's clock, seconds
};
@group(0) @binding(0) var<uniform> props: Props;

// A swaying model's offset now (s: how far, phase, angular speed): mostly along x, a slower part along z.
fn sway_offset(s: vec3f, t: f32) -> vec3f {
    let a = t * s.z + s.y;
    return vec3f(s.x * sin(a), 0.0, s.x * 0.55 * sin(a * 0.73 + s.y * 2.1));
}
// A model's vertex in the world: scaled, turned by its yaw and stood at its place, swaying with its height (place:
// where it stands and its scale; turn: cos and sin of its yaw, how far its top sways, 1 / its mesh's height; wind:
// the sway's phase and angular speed). The lamps and the campfire come with a place that changes nothing.
fn placed(p: vec3f, place: vec4f, turn: vec4f, wind: vec4f, t: f32) -> vec3f {
    let l = p * place.w;
    let h = clamp(p.y * turn.w, 0.0, 1.0);
    return place.xyz + vec3f(l.x * turn.x + l.z * turn.y, l.y, l.z * turn.x - l.x * turn.y)
        + sway_offset(vec3f(turn.z * h * h, wind.x, wind.y), t);
}
// The textured models' pictures, one layer each (a 1x1 white layer when there are none).
@group(0) @binding(1) var modelTex: texture_2d_array<f32>;
@group(0) @binding(2) var modelSampler: sampler;

struct VsOut {
    @builtin(position) pos: vec4f,
    @location(0) color: vec3f,
    @location(1) uv: vec2f,
    @location(2) @interpolate(flat) layer: f32,
};

@vertex
fn vs_props(@location(0) p: vec3f, @location(1) color: vec3f, @location(2) uv: vec2f, @location(3) layer: f32,
            @location(4) place: vec4f, @location(5) turn: vec4f, @location(6) wind: vec4f) -> VsOut {
    let w = vec4f(placed(p, place, turn, wind, props.wind.x), 1.0);
    let mv = vec3f(dot(props.view0, w), dot(props.view1, w), dot(props.view2, w));
    var out: VsOut;
    out.pos = vec4f(mv, 1.0) * props.proj;
    out.color = color;
    out.uv = uv;
    out.layer = layer;
    return out;
}

@fragment
fn fs_props(in: VsOut) -> @location(0) vec4f {
    // Sampled for every fragment (uniform control flow), used only where the vertex names a layer.
    let t = textureSample(modelTex, modelSampler, in.uv, i32(max(in.layer, 0.0)));
    if (in.layer < 0.0) {
        return vec4f(in.color, 1.0);
    }
    if (t.a < 0.5) {
        discard;
    }
    return vec4f(in.color * t.rgb, 1.0);
}
)WGSL";

struct PropVertex {
  float pos[3];
  float color[3];
  float uv[2]{};
  float layer = -1.f;  // a model's picture layer; -1: just the colour
};
struct PropParams {
  std::array<std::array<float, 4>, 3> view;
  Mat4x4<float> projection;
  std::array<float, 4> wind{};  // the stage's clock, for the swaying models
};

struct PropState {
  wgpu::RenderPipeline pipeline;
  uint32_t samples = 0;
  bool motion = false;
  wgpu::Buffer vertices;      // the lamps and the campfire (world space), then every model mesh (its own space)
  uint32_t builtinCount = 0;  // how many vertices before the meshes
  wgpu::Buffer indices;       // the meshes' triangles (make_model_indices)
  wgpu::Buffer places;        // this frame's ModelPlaces: the one that changes nothing, then the models in view
  uint64_t placeCapacity = 0;
  wgpu::Buffer swing;  // the swaying lanterns, posed each frame
  uint64_t swingCapacity = 0;
  wgpu::Buffer params;
  wgpu::TextureView modelTextures;  // the models' pictures (texture_2d_array, mipmapped)
  wgpu::Sampler modelSampler;
  const RelightScene* scene = nullptr;
};
PropState g_props;

// The scene's model pictures as one mipmapped texture array (box-filtered mips; a 1x1 white layer when there are none).
wgpu::TextureView make_model_textures(const RelightScene& scene) {
  const bool none = scene.modelTextures.empty();
  const uint32_t size = none ? 1 : kModelTextureSize;
  const uint32_t layers = none ? 1 : static_cast<uint32_t>(scene.modelTextures.size());
  uint32_t mips = 1;
  while ((size >> mips) > 0) ++mips;
  const wgpu::TextureDescriptor descriptor{
      .label = "Reimagined model textures",
      .usage = wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::CopyDst,
      .dimension = wgpu::TextureDimension::e2D,
      .size = {size, size, layers},
      .format = wgpu::TextureFormat::RGBA8Unorm,
      .mipLevelCount = mips,
  };
  const auto texture = g_device.CreateTexture(&descriptor);
  for (uint32_t layer = 0; layer < layers; ++layer) {
    std::vector<uint8_t> level = none ? std::vector<uint8_t>{255, 255, 255, 255} : scene.modelTextures[layer].rgba;
    uint32_t s = size;
    for (uint32_t mip = 0; mip < mips; ++mip) {
      const wgpu::TexelCopyTextureInfo dst{.texture = texture, .mipLevel = mip, .origin = {0, 0, layer}};
      const wgpu::TexelCopyBufferLayout layout{.bytesPerRow = s * 4, .rowsPerImage = s};
      const wgpu::Extent3D extent{s, s, 1};
      g_queue.WriteTexture(&dst, level.data(), level.size(), &layout, &extent);
      if (s == 1) break;
      const uint32_t h = s / 2;
      std::vector<uint8_t> next(size_t{h} * h * 4);
      for (uint32_t y = 0; y < h; ++y)
        for (uint32_t x = 0; x < h; ++x)
          for (uint32_t ch = 0; ch < 4; ++ch) {
            const auto at = [&](uint32_t xx, uint32_t yy) { return level[(size_t{yy} * s + xx) * 4 + ch]; };
            next[(size_t{y} * h + x) * 4 + ch] = static_cast<uint8_t>(
                (at(2 * x, 2 * y) + at(2 * x + 1, 2 * y) + at(2 * x, 2 * y + 1) + at(2 * x + 1, 2 * y + 1) + 2) / 4);
          }
      level = std::move(next);
      s = h;
    }
  }
  const wgpu::TextureViewDescriptor view{.dimension = wgpu::TextureViewDimension::e2DArray};
  return texture.CreateView(&view);
}

float prop_hash(float x) {
  const float s = std::sin(x * 12.9898f) * 43758.5453f;
  return s - std::floor(s);
}

using V3 = std::array<float, 3>;
V3 v_add(V3 a, V3 b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
V3 v_sub(V3 a, V3 b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
V3 v_mul(V3 a, float s) { return {a[0] * s, a[1] * s, a[2] * s}; }
float v_dot(V3 a, V3 b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
V3 v_cross(V3 a, V3 b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
V3 v_norm(V3 a) {
  const float l = std::sqrt(v_dot(a, a));
  return l > 0.f ? v_mul(a, 1.f / l) : a;
}

void push_tri(std::vector<PropVertex>& out, V3 a, V3 b, V3 c, V3 ca, V3 cb, V3 cc) {
  out.push_back({{a[0], a[1], a[2]}, {ca[0], ca[1], ca[2]}});
  out.push_back({{b[0], b[1], b[2]}, {cb[0], cb[1], cb[2]}});
  out.push_back({{c[0], c[1], c[2]}, {cc[0], cc[1], cc[2]}});
}

// A log from `a` to `b`: bark round the side (a little uneven), cut ends with light wood and a darker rim.
void push_log(std::vector<PropVertex>& out, V3 a, V3 b, float radius, float seed) {
  constexpr int kSides = 10;
  const V3 axis = v_norm(v_sub(b, a));
  const V3 t1 = v_norm(v_cross(std::abs(axis[1]) < 0.9f ? V3{0.f, 1.f, 0.f} : V3{1.f, 0.f, 0.f}, axis));
  const V3 t2 = v_cross(axis, t1);
  const V3 wood{0.66f, 0.47f, 0.26f}, rim{0.36f, 0.22f, 0.11f};
  std::array<V3, kSides> ra, rb;
  std::array<V3, kSides> bark;
  for (int i = 0; i < kSides; ++i) {
    const float ang = 6.2831853f * i / kSides;
    const float r = radius * (0.9f + 0.2f * prop_hash(seed * 7.f + i));
    const V3 off = v_add(v_mul(t1, std::cos(ang) * r), v_mul(t2, std::sin(ang) * r));
    ra[i] = v_add(a, off);
    rb[i] = v_add(b, off);
    const float k = 0.8f + 0.35f * prop_hash(seed * 3.f + i * 1.7f);
    bark[i] = {0.32f * k, 0.19f * k, 0.1f * k};
  }
  for (int i = 0; i < kSides; ++i) {
    const int j = (i + 1) % kSides;
    push_tri(out, ra[i], ra[j], rb[j], bark[i], bark[j], bark[j]);
    push_tri(out, ra[i], rb[j], rb[i], bark[i], bark[j], bark[i]);
    push_tri(out, a, ra[j], ra[i], wood, rim, rim);
    push_tri(out, b, rb[i], rb[j], wood, rim, rim);
  }
}

// A rounded rock: a subdivided octahedron, lumpy, squashed, sitting partly in the ground.
void push_rock(std::vector<PropVertex>& out, V3 centre, float size, float seed) {
  std::vector<std::array<V3, 3>> tris{
      {V3{1, 0, 0}, V3{0, 1, 0}, V3{0, 0, 1}},    {V3{0, 0, 1}, V3{0, 1, 0}, V3{-1, 0, 0}},
      {V3{-1, 0, 0}, V3{0, 1, 0}, V3{0, 0, -1}},  {V3{0, 0, -1}, V3{0, 1, 0}, V3{1, 0, 0}},
      {V3{1, 0, 0}, V3{0, 0, 1}, V3{0, -1, 0}},   {V3{0, 0, 1}, V3{-1, 0, 0}, V3{0, -1, 0}},
      {V3{-1, 0, 0}, V3{0, 0, -1}, V3{0, -1, 0}}, {V3{0, 0, -1}, V3{1, 0, 0}, V3{0, -1, 0}},
  };
  for (int level = 0; level < 2; ++level) {
    std::vector<std::array<V3, 3>> next;
    for (const auto& t : tris) {
      const V3 ab = v_norm(v_add(t[0], t[1])), bc = v_norm(v_add(t[1], t[2])), ca = v_norm(v_add(t[2], t[0]));
      next.push_back({t[0], ab, ca});
      next.push_back({ab, t[1], bc});
      next.push_back({ca, bc, t[2]});
      next.push_back({ab, bc, ca});
    }
    tris = std::move(next);
  }
  const float tone = 0.2f + 0.07f * prop_hash(seed * 5.f);
  const float yaw = prop_hash(seed * 11.f) * 6.2831853f;
  const auto place = [&](V3 n, V3& colour) {
    const float bump = 1.f + 0.16f * (prop_hash(n[0] * 3.1f + n[1] * 5.7f + n[2] * 2.3f + seed) - 0.5f) +
                       0.1f * std::sin(n[0] * 4.f + seed) * std::cos(n[2] * 3.f);
    V3 p{n[0] * 1.15f * bump, n[1] * 0.68f * bump, n[2] * 0.95f * bump};
    p = {p[0] * std::cos(yaw) - p[2] * std::sin(yaw), p[1], p[0] * std::sin(yaw) + p[2] * std::cos(yaw)};
    const float shade = 0.85f + 0.25f * (n[1] * 0.5f + 0.5f);
    colour = {tone * shade, tone * shade * 0.95f, tone * shade * 0.88f};
    return v_add(centre, v_mul(p, size));
  };
  for (const auto& t : tris) {
    V3 c0, c1, c2;
    const V3 p0 = place(t[0], c0), p1 = place(t[1], c1), p2 = place(t[2], c2);
    push_tri(out, p0, p1, p2, c0, c1, c2);
  }
}

std::vector<PropVertex> campfire_mesh(const RelightScene& scene) {
  std::vector<PropVertex> out;
  const V3 base{scene.firePos[0], scene.firePos[1], scene.firePos[2]};
  const float s = scene.fireSize;
  // A teepee of five logs leaning in, their tops crossing just past the middle.
  constexpr int kLogs = 5;
  for (int i = 0; i < kLogs; ++i) {
    const float ang = 6.2831853f * i / kLogs + 0.3f;
    const V3 dir{std::cos(ang), 0.f, std::sin(ang)};
    const V3 foot = v_add(base, v_add(v_mul(dir, 0.68f * s), V3{0.f, 0.05f * s, 0.f}));
    const V3 top = v_add(base, v_add(v_mul(dir, -0.16f * s), V3{0.f, 1.05f * s, 0.f}));
    push_log(out, foot, top, 0.15f * s, static_cast<float>(i) + 1.f);
  }
  // Two short logs lying at the foot.
  push_log(out, v_add(base, V3{-0.85f * s, 0.12f * s, 0.4f * s}), v_add(base, V3{-0.05f * s, 0.12f * s, 0.9f * s}),
           0.13f * s, 9.f);
  push_log(out, v_add(base, V3{0.62f * s, 0.12f * s, -0.72f * s}), v_add(base, V3{0.95f * s, 0.12f * s, 0.18f * s}),
           0.125f * s, 13.f);
  // A ring of rocks.
  constexpr int kRocks = 11;
  for (int i = 0; i < kRocks; ++i) {
    const float ang = 6.2831853f * i / kRocks + 0.15f * prop_hash(i * 2.3f);
    const float size = (0.27f + 0.1f * prop_hash(i * 4.1f)) * s;
    const float ring = 1.3f * s + 0.06f * s * prop_hash(i * 6.7f);
    push_rock(out, v_add(base, V3{std::cos(ang) * ring, size * 0.25f, std::sin(ang) * ring}), size,
              static_cast<float>(i) * 1.37f + 0.5f);
  }
  return out;
}


// ---- Reimagined lamps: 1960s mercury-vapour post-tops ("lamp X GROUND_Y Z"). A fluted cast pole on a plinth, a
// fitter, a ribbed acorn globe and a cap with a finial, kLampHeight tall plus `rise` ("lampheight"). The metal is drawn
// with the props (lit by the stage); the globe glows: drawn after the relighting, unlit, and again into the bloom's
// light target. Its heights are with the light's, at the top of the file.

float lamp_globe_radius(float t) {  // t 0..1 up the globe: narrow at the fitter, widest 40% up, a point at the top
  return 0.21f * std::pow(std::max(std::sin(3.14159265f * (0.18f + 0.8f * t)), 0.f), 0.7f);
}

// A surface of revolution round `base`'s vertical: `profile` (height, radius) rings from bottom to top, `sides` around;
// `flute` > 0 alternates the radius (fluting). Flat-coloured (the stage lights it).
void push_lathe(std::vector<PropVertex>& out, V3 base, const std::vector<std::array<float, 2>>& profile, int sides,
                V3 colour, float flute = 0.f, float turn = 0.f) {
  const auto at = [&](size_t ring, int side) {
    const float a = 6.2831853f * side / sides + turn;
    const float r = profile[ring][1] * (flute > 0.f && (side & 1) ? 1.f - flute : 1.f);
    return v_add(base, V3{std::cos(a) * r, profile[ring][0], std::sin(a) * r});
  };
  for (size_t ring = 0; ring + 1 < profile.size(); ++ring) {
    for (int side = 0; side < sides; ++side) {
      const int next = (side + 1) % sides;
      const V3 a = at(ring, side), b = at(ring, next), c = at(ring + 1, next), d = at(ring + 1, side);
      push_tri(out, a, b, c, colour, colour, colour);
      push_tri(out, a, c, d, colour, colour, colour);
    }
  }
}

void push_lamp_metal(std::vector<PropVertex>& out, V3 g, float rise) {
  const V3 iron{0.07f, 0.1f, 0.09f};    // painted cast iron, dark green-black
  const V3 trim{0.11f, 0.14f, 0.12f};
  const V3 top = v_add(g, V3{0.f, rise, 0.f});  // where the parts above the pole stand
  // Plinth: an octagonal base stepping in to the pole.
  push_lathe(out, g, {{0.f, 0.17f}, {0.24f, 0.17f}, {0.28f, 0.15f}, {0.36f, 0.15f}, {0.42f, 0.11f},
                      {kLampPoleBottom, 0.1f}},
             8, iron);
  // Fluted pole, tapering.
  push_lathe(out, g, {{kLampPoleBottom, 0.085f}, {kLampPoleTop + 0.02f + rise, 0.058f}}, 16, iron, 0.12f);
  // A ring halfway up and the collar at the top.
  push_lathe(out, v_add(g, V3{0.f, 0.5f * rise, 0.f}), {{1.6f, 0.07f}, {1.64f, 0.085f}, {1.7f, 0.085f}, {1.74f, 0.07f}},
             12, trim);
  push_lathe(out, top, {{kLampPoleTop, 0.065f}, {3.02f, 0.09f}, {3.1f, 0.09f}, {kLampGlobeBottom, 0.145f}}, 12, trim);
  // Cap over the globe's top, and the finial.
  const float t = kLampGlobeTop;
  push_lathe(out, top,
             {{t - 0.11f, 0.12f}, {t - 0.08f, 0.14f}, {t - 0.05f, 0.14f}, {t + 0.02f, 0.09f}, {t + 0.07f, 0.035f},
              {t + 0.08f, 0.02f}},
             12, iron);
  push_lathe(out, top, {{t + 0.08f, 0.f}, {t + 0.1f, 0.03f}, {t + 0.13f, 0.035f}, {t + 0.16f, 0.02f}, {t + 0.18f, 0.f}},
             8, trim);
}

// A box round `c` with half-edges `hx`, `hy`, `hz` (any three directions).
void push_box(std::vector<PropVertex>& out, V3 c, V3 hx, V3 hy, V3 hz, V3 colour) {
  const auto corner = [&](int i) {
    return v_add(c, v_add(v_mul(hx, i & 1 ? 1.f : -1.f), v_add(v_mul(hy, i & 2 ? 1.f : -1.f), v_mul(hz, i & 4 ? 1.f : -1.f))));
  };
  static constexpr int kFaces[6][4] = {{0, 2, 6, 4}, {1, 5, 7, 3}, {0, 4, 5, 1}, {2, 3, 7, 6}, {0, 1, 3, 2}, {4, 6, 7, 5}};
  for (const auto& f : kFaces) {
    push_tri(out, corner(f[0]), corner(f[1]), corner(f[2]), colour, colour, colour);
    push_tri(out, corner(f[0]), corner(f[2]), corner(f[3]), colour, colour, colour);
  }
}

// A wall lantern's frame: `out` from the wall (its YAW), `side` along it.
struct WallFrame {
  V3 wall, out, side;
  V3 at(float o, float s, float y) const { return v_add(wall, v_add(v_mul(out, o), v_add(v_mul(side, s), V3{0.f, y, 0.f}))); }
  V3 axis() const { return at(kWallReach, 0.f, 0.f); }  // the globe's axis, at the light's height
};
WallFrame wall_frame(const std::array<float, 4>& l) {
  return {{l[0], l[1], l[2]}, {std::sin(l[3]), 0.f, std::cos(l[3])}, {std::cos(l[3]), 0.f, -std::sin(l[3])}};
}

// Its metal: a backplate on the wall, an arm out under the globe on a diagonal brace, the fitter, and the post-top's
// cap and finial at its scale.
void push_wall_lamp_metal(std::vector<PropVertex>& out, const std::array<float, 4>& l) {
  const V3 iron{0.07f, 0.1f, 0.09f};
  const V3 trim{0.11f, 0.14f, 0.12f};
  const WallFrame w = wall_frame(l);
  const float k = kWallGlobeScale;
  const float armY = kWallGlobeBottom - 0.105f;  // the arm's top, under the fitter
  push_box(out, w.at(0.015f, 0.f, armY - 0.06f), v_mul(w.out, 0.015f), v_mul(w.side, 0.065f), V3{0.f, 0.19f, 0.f},
           iron);
  push_box(out, w.at(0.037f, 0.f, armY - 0.06f), v_mul(w.out, 0.008f), v_mul(w.side, 0.045f), V3{0.f, 0.15f, 0.f},
           trim);
  push_box(out, w.at(0.5f * (0.03f + kWallReach + 0.02f), 0.f, armY - 0.016f),
           v_mul(w.out, 0.5f * (kWallReach + 0.02f - 0.03f)), v_mul(w.side, 0.02f), V3{0.f, 0.016f, 0.f}, iron);
  const V3 b0 = w.at(0.03f, 0.f, armY - 0.2f), b1 = w.at(kWallReach - 0.06f, 0.f, armY - 0.02f);
  const V3 along = v_mul(v_sub(b1, b0), 0.5f);
  push_box(out, v_add(b0, along), along, v_mul(w.side, 0.014f), v_mul(v_norm(v_cross(w.side, along)), 0.014f), iron);
  push_lathe(out, w.at(kWallReach, 0.f, armY),
             {{0.f, 0.03f}, {0.03f, 0.038f}, {0.07f, 0.05f}, {0.105f, 0.075f}}, 12, trim);
  // The cap and finial: the post-top's, from its globe's top, scaled.
  const float t = kWallGlobeBottom + k * (kLampGlobeTop - kLampGlobeBottom);
  std::vector<std::array<float, 2>> cap{{-0.11f, 0.12f}, {-0.08f, 0.14f}, {-0.05f, 0.14f}, {0.02f, 0.09f},
                                        {0.07f, 0.035f}, {0.08f, 0.02f}};
  std::vector<std::array<float, 2>> finial{{0.08f, 0.f}, {0.1f, 0.03f}, {0.13f, 0.035f}, {0.16f, 0.02f}, {0.18f, 0.f}};
  for (auto* p : {&cap, &finial})
    for (auto& r : *p) r = {t + k * r[0], k * r[1]};
  push_lathe(out, w.axis(), cap, 12, iron);
  push_lathe(out, w.axis(), finial, 8, trim);
}

struct GlobeVertex {
  float pos[3];
  float normal[3];
  float uv[2];  // round (0..1), up (0..1)
};

// The ribbed acorn globe standing on `bottom`, `scale` of a post-top's.
void push_globe(std::vector<GlobeVertex>& out, V3 bottom, float scale) {
  constexpr int kSides = 32;
  constexpr int kRings = 14;
  const float y0 = kLampGlobeBottom - 0.01f, y1 = kLampGlobeTop - 0.02f;
  const auto vertex = [&](int ring, int side) {
    const float t = static_cast<float>(ring) / kRings;
    const float a = 6.2831853f * side / kSides;
    const float r = lamp_globe_radius(t);
    const float dt = 1e-3f;
    const float slope = (lamp_globe_radius(std::min(t + dt, 1.f)) - lamp_globe_radius(std::max(t - dt, 0.f))) /
                        ((std::min(t + dt, 1.f) - std::max(t - dt, 0.f)) * (y1 - y0));
    const V3 n = v_norm(V3{std::cos(a), -slope, std::sin(a)});
    GlobeVertex v{};
    v.pos[0] = bottom[0] + std::cos(a) * r * scale;  // the slope keeps: both axes scale alike
    v.pos[1] = bottom[1] + t * (y1 - y0) * scale;
    v.pos[2] = bottom[2] + std::sin(a) * r * scale;
    std::copy(n.begin(), n.end(), v.normal);
    v.uv[0] = static_cast<float>(side) / kSides;
    v.uv[1] = t;
    return v;
  };
  for (int ring = 0; ring < kRings; ++ring) {
    for (int side = 0; side < kSides; ++side) {
      const GlobeVertex a = vertex(ring, side), b = vertex(ring, side + 1), c = vertex(ring + 1, side + 1),
                        d = vertex(ring + 1, side);
      out.insert(out.end(), {a, b, c, a, c, d});
    }
  }
}

void push_lamp_globe(std::vector<GlobeVertex>& out, V3 g) {
  push_globe(out, v_add(g, V3{0.f, kLampGlobeBottom - 0.01f, 0.f}), 1.f);
}

void push_wall_lamp_globe(std::vector<GlobeVertex>& out, const std::array<float, 4>& l) {
  push_globe(out, v_add(wall_frame(l).axis(), V3{0.f, kWallGlobeBottom, 0.f}), kWallGlobeScale);
}

// ---- Lanterns ("lantern", "pathlantern"): warm carriage lanterns. The iron is drawn with the props; the glass glows
// like the globes (encode_lamp_glow), in a warm colour.

// A hanging lantern's frame: round the middle of its glass `c`, `out` the way its arm points (its YAW), `side` across,
// `k` its size (every length in the lantern's own units is multiplied by it).
struct LanternFrame {
  V3 c, out, side;
  float k;
  V3 at(float o, float s, float y) const {
    return v_add(c, v_mul(v_add(v_mul(out, o), v_add(v_mul(side, s), V3{0.f, y, 0.f})), k));
  }
  V3 dir(float o, float s) const { return v_add(v_mul(out, o), v_mul(side, s)); }
};
using Lantern = std::array<float, 9>;  // as RelightScene::lanterns holds them
LanternFrame lantern_frame(const Lantern& l) {
  return {{l[0], l[1], l[2]}, {std::sin(l[3]), 0.f, std::cos(l[3])}, {std::cos(l[3]), 0.f, -std::sin(l[3])}, l[4]};
}
// The two hanging lanterns: "lantern" (a carriage lantern) and "boxlantern".
enum LanternStyle : int { kCarriageLantern = 0, kBoxLantern = 1 };
int lantern_style(const Lantern& l) { return l[8] > 0.5f ? kBoxLantern : kCarriageLantern; }
// Their bodies in their own units (size 1), from the glass's middle: the glass from y0 to y1, half as wide as h0 at its
// foot and h1 at its top; the ring at the roof's top up to kLanternTop (both).
struct LanternGlass {
  float y0, y1, h0, h1;
};
constexpr LanternGlass kLanternGlass[2] = {{-0.13f, 0.13f, 0.14f, 0.165f}, {-0.12f, 0.12f, 0.15f, 0.15f}};
constexpr float kLanternTop = 0.43f;

// A hanging lantern sways round the top of its chain (where it hangs from the arm or the ring): across the arm by its
// SWING at most, along it by half that, each to its own slow beat (the game's porch lanterns: about 4.4 and 6.1 seconds),
// each lantern a little out of step with the others.
constexpr float kSwingAcrossPeriod = 4.4f;
constexpr float kSwingAlongPeriod = 6.1f;
float stage_seconds() {
  static const auto start = std::chrono::steady_clock::now();
  return std::chrono::duration<float>(std::chrono::steady_clock::now() - start).count();
}
V3 lantern_pivot(const Lantern& l) {
  return v_add(lantern_frame(l).at(0.f, 0.f, kLanternTop), V3{0.f, l[6], 0.f});
}
struct LanternSwing {
  V3 pivot;
  std::array<V3, 3> rows;  // the rotation
  V3 point(V3 p) const {
    const V3 d = v_sub(p, pivot);
    return v_add(pivot, V3{v_dot(rows[0], d), v_dot(rows[1], d), v_dot(rows[2], d)});
  }
  V3 direction(V3 d) const { return {v_dot(rows[0], d), v_dot(rows[1], d), v_dot(rows[2], d)}; }
};
std::array<V3, 3> rotation_about(V3 u, float angle) {
  const float c = std::cos(angle), s = std::sin(angle), k = 1.f - c;
  return {V3{c + k * u[0] * u[0], k * u[0] * u[1] - s * u[2], k * u[0] * u[2] + s * u[1]},
          V3{k * u[1] * u[0] + s * u[2], c + k * u[1] * u[1], k * u[1] * u[2] - s * u[0]},
          V3{k * u[2] * u[0] - s * u[1], k * u[2] * u[1] + s * u[0], c + k * u[2] * u[2]}};
}
LanternSwing lantern_swing(const Lantern& l, float t) {
  const LanternFrame f = lantern_frame(l);
  const float phase = 6.2831853f * (l[0] * 0.37f + l[2] * 0.61f - std::floor(l[0] * 0.37f + l[2] * 0.61f));
  const float across = l[7] * std::sin(6.2831853f * t / kSwingAcrossPeriod + phase);
  const float along = 0.5f * l[7] * std::sin(6.2831853f * t / kSwingAlongPeriod + 1.7f * phase);
  const auto a = rotation_about(f.out, across), b = rotation_about(f.side, along);
  LanternSwing swing{lantern_pivot(l), {}};
  for (int r = 0; r < 3; ++r)
    for (int c = 0; c < 3; ++c) swing.rows[r][c] = b[r][0] * a[0][c] + b[r][1] * a[1][c] + b[r][2] * a[2][c];
  return swing;
}

// A square frustum in a lantern's frame (its own units): from height y0 (half-width h0) to y1 (h1), sides and caps.
void push_frustum(std::vector<PropVertex>& out, const LanternFrame& f, float y0, float h0, float y1, float h1, V3 colour) {
  static constexpr float kSign[4][2] = {{1.f, 1.f}, {-1.f, 1.f}, {-1.f, -1.f}, {1.f, -1.f}};
  std::array<V3, 4> lo, hi;
  for (int i = 0; i < 4; ++i) {
    lo[i] = f.at(kSign[i][0] * h0, kSign[i][1] * h0, y0);
    hi[i] = f.at(kSign[i][0] * h1, kSign[i][1] * h1, y1);
  }
  for (int i = 0; i < 4; ++i) {
    const int j = (i + 1) % 4;
    push_tri(out, lo[i], lo[j], hi[j], colour, colour, colour);
    push_tri(out, lo[i], hi[j], hi[i], colour, colour, colour);
  }
  push_tri(out, lo[0], lo[2], lo[1], colour, colour, colour);
  push_tri(out, lo[0], lo[3], lo[2], colour, colour, colour);
  push_tri(out, hi[0], hi[1], hi[2], colour, colour, colour);
  push_tri(out, hi[0], hi[2], hi[3], colour, colour, colour);
}

// A bar from `a` to `b` (world), `t` thick (half), its faces square to `up` where it can be.
void push_bar(std::vector<PropVertex>& out, V3 a, V3 b, float t, V3 colour) {
  const V3 along = v_mul(v_sub(b, a), 0.5f);
  const V3 axis = v_norm(along);
  const V3 n1 = v_norm(v_cross(std::abs(axis[1]) < 0.9f ? V3{0.f, 1.f, 0.f} : V3{1.f, 0.f, 0.f}, axis));
  const V3 n2 = v_cross(axis, n1);
  push_box(out, v_add(a, along), along, v_mul(n1, t), v_mul(n2, t), colour);
}

// A chain hanging from `top` down to `bottom` (world, one above the other): oval links of `link` length, each turned a
// quarter from the last.
void push_chain(std::vector<PropVertex>& out, V3 top, V3 bottom, float link, V3 a, V3 b, V3 colour) {
  const float length = top[1] - bottom[1];
  if (length <= 0.f) return;
  const int links = std::max(1, static_cast<int>(std::round(length / (link * 0.8f))));
  const float step = length / links;
  const float t = link * 0.09f;
  for (int i = 0; i < links; ++i) {
    const V3 across = v_mul(i & 1 ? b : a, link * 0.28f);
    const float y1 = top[1] - i * step + t, y0 = top[1] - (i + 1) * step - t;
    const V3 u{bottom[0], y1, bottom[2]}, d{bottom[0], y0, bottom[2]};
    push_bar(out, v_add(u, across), v_add(d, across), t, colour);
    push_bar(out, v_sub(u, across), v_sub(d, across), t, colour);
    push_bar(out, v_sub(u, across), v_add(u, across), t, colour);
    push_bar(out, v_sub(d, across), v_add(d, across), t, colour);
  }
}

// A carriage lantern's body: the base and its pan with a drop, posts up the glass's corners, the eave and the pyramid
// roof up to its ring.
void push_carriage_body(std::vector<PropVertex>& out, const LanternFrame& f, V3 iron, V3 trim) {
  const float k = f.k;
  const LanternGlass& g = kLanternGlass[kCarriageLantern];
  push_frustum(out, f, g.y0 - 0.035f, 0.2f, g.y0, 0.2f, iron);             // the base
  push_frustum(out, f, g.y0 - 0.11f, 0.07f, g.y0 - 0.035f, 0.18f, iron);   // its pan
  push_lathe(out, f.at(0.f, 0.f, g.y0 - 0.11f), {{-0.07f * k, 0.f}, {-0.05f * k, 0.03f * k}, {-0.02f * k, 0.035f * k},
                                                  {0.f, 0.025f * k}}, 8, trim);  // the drop
  for (int i = 0; i < 4; ++i) {  // the corner posts, leaning out with the glass
    const float so = i & 1 ? 1.f : -1.f, ss = i & 2 ? 1.f : -1.f;
    const float h0 = g.h0 + 0.01f, h1 = g.h1 + 0.01f;
    push_bar(out, f.at(so * h0, ss * h0, g.y0), f.at(so * h1, ss * h1, g.y1), 0.012f * k, trim);
  }
  push_frustum(out, f, g.y1, 0.175f, g.y1 + 0.025f, 0.18f, trim);           // the top rail
  push_frustum(out, f, g.y1 + 0.025f, 0.25f, g.y1 + 0.05f, 0.25f, iron);    // the eave
  push_frustum(out, f, g.y1 + 0.05f, 0.235f, kLanternTop - 0.1f, 0.035f, iron);  // the roof
  push_frustum(out, f, kLanternTop - 0.1f, 0.035f, kLanternTop - 0.07f, 0.035f, trim);
}

// A box lantern's body: a font under the glass that widens upward to a lip, with a drop under it; square glass with
// posts at its corners, a wire guard (two bars down each face, a band round the middle); a wide eave and a pagoda roof
// that curves in to a finial, up to its ring.
void push_box_body(std::vector<PropVertex>& out, const LanternFrame& f, V3 iron, V3 trim) {
  const float k = f.k;
  const LanternGlass& g = kLanternGlass[kBoxLantern];
  push_frustum(out, f, -0.38f, 0.13f, -0.36f, 0.13f, trim);     // the font's foot
  push_frustum(out, f, -0.36f, 0.12f, -0.15f, 0.17f, iron);     // the font
  push_frustum(out, f, -0.15f, 0.19f, g.y0, 0.19f, trim);       // its lip
  push_lathe(out, f.at(0.f, 0.f, -0.38f), {{-0.1f * k, 0.f}, {-0.07f * k, 0.025f * k}, {-0.03f * k, 0.04f * k},
                                            {0.f, 0.03f * k}}, 8, trim);  // the drop
  for (int i = 0; i < 4; ++i) {
    const float so = i & 1 ? 1.f : -1.f, ss = i & 2 ? 1.f : -1.f;
    const float h = g.h0 + 0.012f;
    push_bar(out, f.at(so * h, ss * h, g.y0), f.at(so * h, ss * h, g.y1), 0.014f * k, trim);  // the corner posts
    const float face = so * (g.h0 + 0.022f), across = ss * 0.06f;                              // the guard's bars
    push_bar(out, f.at(face, across, g.y0), f.at(face, across, g.y1), 0.007f * k, iron);
    push_bar(out, f.at(across, face, g.y0), f.at(across, face, g.y1), 0.007f * k, iron);
  }
  push_frustum(out, f, -0.008f, g.h0 + 0.026f, 0.008f, g.h0 + 0.026f, iron);  // the guard's band
  push_frustum(out, f, g.y1, 0.18f, g.y1 + 0.025f, 0.18f, trim);             // the top rail
  push_frustum(out, f, g.y1 + 0.025f, 0.27f, g.y1 + 0.045f, 0.27f, iron);    // the eave
  push_frustum(out, f, g.y1 + 0.045f, 0.26f, 0.215f, 0.15f, iron);           // the roof, steepening as it rises
  push_frustum(out, f, 0.215f, 0.15f, 0.3f, 0.045f, iron);
  push_lathe(out, f.at(0.f, 0.f, 0.3f), {{0.f, 0.04f * k}, {0.025f * k, 0.028f * k}, {0.045f * k, 0.032f * k},
                                          {0.06f * k, 0.014f * k}}, 8, trim);  // the finial
  push_frustum(out, f, 0.355f, 0.03f, kLanternTop - 0.07f, 0.03f, trim);
}

// A hanging lantern's iron: its body, the ring on top and the chain DROP above it into `hanging` (what sways); the ring
// it hangs from or, with REACH, the arm from the wall into `fixed`.
void push_lantern_metal(std::vector<PropVertex>& hanging, std::vector<PropVertex>& fixed, const Lantern& l) {
  const V3 iron{0.07f, 0.1f, 0.09f};
  const V3 trim{0.11f, 0.14f, 0.12f};
  const LanternFrame f = lantern_frame(l);
  const float k = f.k;
  if (lantern_style(l) == kBoxLantern) {
    push_box_body(hanging, f, iron, trim);
  } else {
    push_carriage_body(hanging, f, iron, trim);
  }
  // The ring on top (a link standing across the arm).
  const V3 ringBottom = f.at(0.f, 0.f, kLanternTop - 0.07f), ringTop = f.at(0.f, 0.f, kLanternTop);
  const float t = 0.01f * k;
  const V3 a = v_mul(f.side, 0.03f * k);
  push_bar(hanging, v_add(ringBottom, a), v_add(ringTop, a), t, iron);
  push_bar(hanging, v_sub(ringBottom, a), v_sub(ringTop, a), t, iron);
  push_bar(hanging, v_sub(ringTop, a), v_add(ringTop, a), t, iron);
  // The chain, and what it hangs from.
  const float reach = l[5];
  const V3 hang = lantern_pivot(l);
  const float link = std::clamp(0.07f * k, 0.05f, 0.16f);
  push_chain(hanging, hang, ringTop, link, f.out, f.side, iron);
  std::vector<PropVertex>& out = fixed;
  if (reach <= 0.f) {  // a ring to hang it from a hook already there
    const V3 b = v_mul(f.out, link * 0.35f);
    const V3 up{0.f, link * 0.7f, 0.f};
    push_bar(out, v_add(hang, b), v_add(v_add(hang, b), up), t, iron);
    push_bar(out, v_sub(hang, b), v_add(v_sub(hang, b), up), t, iron);
    push_bar(out, v_add(v_sub(hang, b), up), v_add(v_add(hang, b), up), t, iron);
    push_bar(out, v_sub(hang, b), v_add(hang, b), t, iron);
    return;
  }
  // The arm: a square bar from a backplate on the wall out past the chain, a scroll at its end, a brace below.
  const float bar = std::clamp(0.022f * k, 0.018f, 0.05f);
  const V3 wall = v_sub(hang, v_mul(f.out, reach));
  const float past = std::min(0.25f * k, reach * 0.4f);  // how far the arm goes on past the chain
  const V3 tip = v_add(hang, v_mul(f.out, past));
  push_box(out, v_add(v_add(wall, v_mul(f.out, bar * 0.6f)), V3{0.f, -bar * 2.f, 0.f}), v_mul(f.out, bar * 0.6f),
           v_mul(f.side, bar * 3.2f), V3{0.f, bar * 6.f, 0.f}, iron);
  push_box(out, v_add(v_add(wall, v_mul(f.out, 0.5f * (reach + past))), V3{0.f, bar, 0.f}),
           v_mul(f.out, 0.5f * (reach + past)), v_mul(f.side, bar), V3{0.f, bar, 0.f}, iron);
  push_lathe(out, v_add(tip, V3{0.f, bar * 2.f, 0.f}),
             {{-bar * 2.2f, 0.f}, {-bar * 1.6f, bar * 1.3f}, {-bar * 0.6f, bar * 1.5f}, {0.f, bar * 0.6f}, {0.f, 0.f}}, 8,
             trim);
  const float braceDrop = std::min(reach * 0.7f, 0.6f * k);
  push_bar(out, v_add(wall, V3{0.f, -braceDrop, 0.f}), v_add(wall, v_add(v_mul(f.out, reach * 0.6f), V3{0.f, 0.f, 0.f})),
           bar * 0.7f, iron);
  push_bar(out, v_add(hang, V3{0.f, bar * 0.5f, 0.f}), v_add(hang, V3{0.f, -link * 0.15f, 0.f}), t, iron);  // the hook
}

// A path lantern's iron: a round plinth and post, a collar, the flared seat, posts up the glass's 8 corners, the roof
// and its knob.
void push_path_lantern_metal(std::vector<PropVertex>& out, const std::array<float, 4>& l) {
  const V3 iron{0.07f, 0.1f, 0.09f};
  const V3 trim{0.11f, 0.14f, 0.12f};
  const V3 g{l[0], l[1], l[2]};
  const float turn = l[3];
  const float b = kPathLanternGlassBottom, t = kPathLanternGlassTop;
  push_lathe(out, g, {{-0.1f, 0.1f}, {0.03f, 0.1f}, {0.06f, 0.075f}, {0.09f, 0.05f}}, 8, iron, 0.f, turn);
  push_lathe(out, g, {{0.09f, 0.042f}, {b - 0.1f, 0.036f}}, 8, iron, 0.f, turn);
  push_lathe(out, g, {{b - 0.12f, 0.05f}, {b - 0.09f, 0.055f}, {b - 0.06f, 0.11f}, {b - 0.02f, 0.15f}, {b, 0.15f}}, 8,
             trim, 0.f, turn);
  for (int i = 0; i < 8; ++i) {
    const float a = 6.2831853f * i / 8.f + turn;
    push_bar(out, v_add(g, V3{std::cos(a) * 0.125f, b, std::sin(a) * 0.125f}),
             v_add(g, V3{std::cos(a) * 0.14f, t, std::sin(a) * 0.14f}), 0.008f, trim);
  }
  push_lathe(out, g, {{t, 0.14f}, {t, 0.18f}, {t + 0.03f, 0.18f}, {t + 0.09f, 0.08f}, {t + 0.11f, 0.035f}}, 8, iron, 0.f,
             turn);
  push_lathe(out, g, {{t + 0.11f, 0.02f}, {t + 0.13f, 0.035f}, {t + 0.16f, 0.02f}, {t + 0.17f, 0.f}}, 8, trim, 0.f, turn);
}

// Glass: a flat pane from the bottom edge (a, b) to the top edge (d, c), its normal `n`; up the uv from 0 to 1 (the
// glow's warmest band a little under the middle).
void push_pane(std::vector<GlobeVertex>& out, V3 a, V3 b, V3 c, V3 d, V3 n) {
  const auto vertex = [&](V3 p, float up) {
    GlobeVertex v{};
    std::copy(p.begin(), p.end(), v.pos);
    std::copy(n.begin(), n.end(), v.normal);
    v.uv[0] = 0.f;  // no ribs
    v.uv[1] = up;
    return v;
  };
  const GlobeVertex va = vertex(a, 0.f), vb = vertex(b, 0.f), vc = vertex(c, 1.f), vd = vertex(d, 1.f);
  out.insert(out.end(), {va, vb, vc, va, vc, vd});
}

void push_lantern_glass(std::vector<GlobeVertex>& out, const Lantern& l) {
  const LanternFrame f = lantern_frame(l);
  const LanternGlass& g = kLanternGlass[lantern_style(l)];
  static constexpr float kSign[4][2] = {{1.f, 1.f}, {-1.f, 1.f}, {-1.f, -1.f}, {1.f, -1.f}};
  for (int i = 0; i < 4; ++i) {
    const int j = (i + 1) % 4;
    const V3 n = v_norm(f.dir(kSign[i][0] + kSign[j][0], kSign[i][1] + kSign[j][1]));
    push_pane(out, f.at(kSign[i][0] * g.h0, kSign[i][1] * g.h0, g.y0), f.at(kSign[j][0] * g.h0, kSign[j][1] * g.h0, g.y0),
              f.at(kSign[j][0] * g.h1, kSign[j][1] * g.h1, g.y1), f.at(kSign[i][0] * g.h1, kSign[i][1] * g.h1, g.y1), n);
  }
}

void push_path_lantern_glass(std::vector<GlobeVertex>& out, const std::array<float, 4>& l) {
  const V3 g{l[0], l[1], l[2]};
  for (int i = 0; i < 8; ++i) {
    const float a0 = 6.2831853f * i / 8.f + l[3], a1 = 6.2831853f * (i + 1) / 8.f + l[3];
    const float am = 0.5f * (a0 + a1);
    const auto at = [&](float a, float r, float y) { return v_add(g, V3{std::cos(a) * r, y, std::sin(a) * r}); };
    push_pane(out, at(a0, 0.12f, kPathLanternGlassBottom), at(a1, 0.12f, kPathLanternGlassBottom),
              at(a1, 0.135f, kPathLanternGlassTop), at(a0, 0.135f, kPathLanternGlassTop),
              V3{std::cos(am), 0.f, std::sin(am)});
  }
}

// The glass as a solid, for the shadow maps.
void push_lantern_glass_solid(std::vector<PropVertex>& out, const Lantern& l) {
  const LanternGlass& g = kLanternGlass[lantern_style(l)];
  push_frustum(out, lantern_frame(l), g.y0, g.h0, g.y1, g.h1, V3{});
}

// The swaying lanterns' parts that sway, as they hang at rest; posed for each frame by swung_lanterns.
struct SwingParts {
  const RelightScene* scene = nullptr;
  std::vector<size_t> lanterns;                    // their indices in the scene's
  std::vector<std::vector<PropVertex>> metal;      // body, ring and chain
  std::vector<std::vector<PropVertex>> solid;      // the glass as a solid, for the shadow maps
  std::vector<std::vector<GlobeVertex>> glass;
  size_t metalCount = 0, solidCount = 0, glassCount = 0;
};
SwingParts g_swingParts;

const SwingParts& swing_parts(const RelightScene& scene) {
  auto& p = g_swingParts;
  if (p.scene == &scene) return p;
  p = SwingParts{};
  p.scene = &scene;
  std::vector<PropVertex> fixed;
  for (size_t i = 0; i < scene.lanterns.size(); ++i) {
    const auto& l = scene.lanterns[i];
    if (l[7] <= 0.f) continue;
    p.lanterns.push_back(i);
    push_lantern_metal(p.metal.emplace_back(), fixed, l);
    push_lantern_glass_solid(p.solid.emplace_back(), l);
    push_lantern_glass(p.glass.emplace_back(), l);
    p.metalCount += p.metal.back().size();
    p.solidCount += p.solid.back().size();
    p.glassCount += p.glass.back().size();
  }
  return p;
}

// The swaying parts posed for time `t`: the metal (and with `solids`, the glass as a solid after it) into `props`, the
// glass into `glass` (either may be null).
void swung_lanterns(const RelightScene& scene, float t, std::vector<PropVertex>* props, bool solids,
                    std::vector<GlobeVertex>* glass) {
  const auto& p = swing_parts(scene);
  for (size_t n = 0; n < p.lanterns.size(); ++n) {
    const LanternSwing swing = lantern_swing(scene.lanterns[p.lanterns[n]], t);
    const auto pose = [&](const std::vector<PropVertex>& rest) {
      for (PropVertex v : rest) {
        const V3 q = swing.point(V3{v.pos[0], v.pos[1], v.pos[2]});
        std::copy(q.begin(), q.end(), v.pos);
        props->push_back(v);
      }
    };
    if (props != nullptr) {
      pose(p.metal[n]);
      if (solids) pose(p.solid[n]);
    }
    if (glass != nullptr) {
      for (GlobeVertex v : p.glass[n]) {
        const V3 q = swing.point(V3{v.pos[0], v.pos[1], v.pos[2]});
        const V3 m = swing.direction(V3{v.normal[0], v.normal[1], v.normal[2]});
        std::copy(q.begin(), q.end(), v.pos);
        std::copy(m.begin(), m.end(), v.normal);
        glass->push_back(v);
      }
    }
  }
}

// A vertex buffer rewritten each frame (grown as needed). `bytes` is a whole number of vertices of 4-byte floats.
void write_dynamic(wgpu::Buffer& buffer, uint64_t& capacity, const void* data, uint64_t bytes, const char* label) {
  if (bytes == 0) return;
  if (!buffer || capacity < bytes) {
    const wgpu::BufferDescriptor descriptor{
        .label = label, .usage = wgpu::BufferUsage::Vertex | wgpu::BufferUsage::CopyDst, .size = bytes};
    buffer = g_device.CreateBuffer(&descriptor);
    capacity = bytes;
  }
  g_queue.WriteBuffer(buffer, 0, data, bytes);
}
void push_path_lantern_glass_solid(std::vector<PropVertex>& out, const std::array<float, 4>& l) {
  push_lathe(out, V3{l[0], l[1], l[2]}, {{kPathLanternGlassBottom, 0.12f}, {kPathLanternGlassTop, 0.135f}}, 8, V3{},
             0.f, l[3]);
}

bool has_lamps(const RelightScene& scene) noexcept {
  return !scene.lamps.empty() || !scene.wallLamps.empty() || !scene.lanterns.empty() || !scene.pathLanterns.empty();
}

// Anything drawn in the props pass: the campfire, the lamps and lanterns, the models.
bool has_props(const RelightScene& scene) noexcept {
  return scene.hasFire || has_lamps(scene) || !scene.modelInstances.empty();
}

// Every model mesh's vertices, in its own space (ModelMesh::firstVertex counts from the first one pushed).
void push_model_meshes(std::vector<PropVertex>& out, const RelightScene& scene) {
  for (const auto& v : scene.modelVertices)
    out.push_back({{v.pos[0], v.pos[1], v.pos[2]}, {v.color[0], v.color[1], v.color[2]}, {v.uv[0], v.uv[1]}, v.layer});
}

// A model's place as the vertex shaders take it (`placed` in the WGSL), one per instance. The default changes nothing:
// each pass's first place, for the lamps and the campfire, whose vertices are in world space already.
struct ModelPlace {
  float place[4] = {0.f, 0.f, 0.f, 1.f};  // where it stands, its scale
  float turn[4] = {1.f, 0.f, 0.f, 0.f};   // cos and sin of its yaw, how far its top sways, 1 / its mesh's height
  float wind[4] = {};                      // the sway's phase and angular speed
};
static_assert(sizeof(ModelPlace) == 48, "model place layout");
// The places' vertex buffer layout (one place per instance), their attributes from shader location `first` on.
struct ModelPlaceLayout {
  std::array<wgpu::VertexAttribute, 3> attributes;
  explicit ModelPlaceLayout(uint32_t first) {
    for (uint32_t i = 0; i < attributes.size(); ++i)
      attributes[i] = {.format = wgpu::VertexFormat::Float32x4, .offset = 16 * i, .shaderLocation = first + i};
  }
  wgpu::VertexBufferLayout layout() const {
    return {.stepMode = wgpu::VertexStepMode::Instance,
            .arrayStride = sizeof(ModelPlace),
            .attributeCount = attributes.size(),
            .attributes = attributes.data()};
  }
};

// A pass's four side planes in world space (a point is inside where dot(plane.xyz, p) + plane.w >= 0), from the
// world-to-view matrix (rows of a 3x4) and the view-to-clip matrix (rows of a 4x4): -w <= x <= w and -w <= y <= w.
using SidePlanes = std::array<std::array<float, 4>, 4>;
SidePlanes side_planes(const std::array<float, 12>& view, const std::array<std::array<float, 4>, 4>& clip) {
  float m[4][4];  // world to clip, rows
  for (int r = 0; r < 4; ++r)
    for (int c = 0; c < 4; ++c)
      m[r][c] = clip[r][0] * view[c] + clip[r][1] * view[4 + c] + clip[r][2] * view[8 + c] + (c == 3 ? clip[r][3] : 0.f);
  SidePlanes planes{};
  int k = 0;
  for (int axis = 0; axis < 2; ++axis)
    for (const float sign : {1.f, -1.f}) {
      auto& p = planes[k++];
      for (int c = 0; c < 4; ++c) p[c] = m[3][c] + sign * m[axis][c];
      const float len = std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
      if (len > 1e-12f)
        for (float& x : p) x /= len;
      else
        p = {0.f, 0.f, 0.f, 1.f};  // no plane: everything is inside
    }
  return planes;
}

// The models' triangles (RelightScene::modelIndices) as an index buffer; none when the scene has no models.
wgpu::Buffer make_model_indices(const RelightScene& scene) {
  if (scene.modelIndices.empty()) return nullptr;
  const wgpu::BufferDescriptor descriptor{
      .label = "Reimagined model triangles",
      .usage = wgpu::BufferUsage::Index | wgpu::BufferUsage::CopyDst,
      .size = scene.modelIndices.size() * sizeof(uint32_t),
  };
  wgpu::Buffer buffer = g_device.CreateBuffer(&descriptor);
  g_queue.WriteBuffer(buffer, 0, scene.modelIndices.data(), descriptor.size);
  return buffer;
}

// The models a pass draws: those whose ball reaches inside its side planes and, for a lamp's shadow map, within the
// lamp's light (`light`: its place and how far it shines; nullptr otherwise). `places` starts with the place that
// changes nothing; `runs` has a mesh, its first place and how many, for one instanced draw each.
struct ModelDraws {
  std::vector<ModelPlace> places;
  std::vector<std::array<uint32_t, 3>> runs;
};
void models_in_view(const RelightScene& scene, const SidePlanes& planes, const float* light, ModelDraws& out) {
  out.places.assign(1, ModelPlace{});
  out.runs.clear();
  for (const auto& in : scene.modelInstances) {
    bool seen = true;
    for (const auto& p : planes)
      if (p[0] * in.centre[0] + p[1] * in.centre[1] + p[2] * in.centre[2] + p[3] < -in.radius) {
        seen = false;
        break;
      }
    if (seen && light != nullptr) {
      const float d[3] = {in.centre[0] - light[0], in.centre[1] - light[1], in.centre[2] - light[2]};
      const float reach = light[3] + in.radius;
      seen = d[0] * d[0] + d[1] * d[1] + d[2] * d[2] <= reach * reach;
    }
    if (!seen) continue;
    const float top = scene.modelMeshes[in.mesh].top;
    if (out.runs.empty() || out.runs.back()[0] != in.mesh)
      out.runs.push_back({in.mesh, static_cast<uint32_t>(out.places.size()), 0u});
    ++out.runs.back()[2];
    out.places.push_back({{in.pos[0], in.pos[1], in.pos[2], in.scale},
                          {in.cosYaw, in.sinYaw, in.sway, top > 0.f ? 1.f / top : 0.f},
                          {in.phase, in.speed, 0.f, 0.f}});
  }
}

constexpr char kGlobeWgsl[] = R"WGSL(
struct Globe {
    view0: vec4f,
    view1: vec4f,
    view2: vec4f,
    proj: mat4x4f,
    core: vec4f,
    rim: vec4f,
};
@group(0) @binding(0) var<uniform> globe: Globe;

struct VsOut {
    @builtin(position) pos: vec4f,
    @location(0) view_pos: vec3f,
    @location(1) normal: vec3f,
    @location(2) uv: vec2f,
};

@vertex
fn vs_globe(@location(0) p: vec3f, @location(1) n: vec3f, @location(2) uv: vec2f) -> VsOut {
    let w = vec4f(p, 1.0);
    let mv = vec3f(dot(globe.view0, w), dot(globe.view1, w), dot(globe.view2, w));
    var out: VsOut;
    out.pos = vec4f(mv, 1.0) * globe.proj;
    out.view_pos = mv;
    out.normal = vec3f(dot(globe.view0.xyz, n), dot(globe.view1.xyz, n), dot(globe.view2.xyz, n));
    out.uv = uv;
    return out;
}

// Frosted ribbed glass lit from inside by the arc tube: hottest where it faces the camera and round the tube's height,
// the cool blue-green of mercury toward the edges, the ribs a little darker between.
@fragment
fn fs_globe(in: VsOut) -> @location(0) vec4f {
    let n = normalize(in.normal);
    let facing = clamp(abs(dot(n, normalize(-in.view_pos))), 0.0, 1.0);
    let rib = 0.84 + 0.16 * abs(cos(in.uv.x * 3.14159265 * 16.0));
    let tube = 1.0 - smoothstep(0.15, 0.45, abs(in.uv.y - 0.42));
    let hot = clamp(pow(facing, 1.6) * (0.55 + 0.45 * tube), 0.0, 1.0);
    let col = mix(globe.rim.rgb, globe.core.rgb, hot) * rib;
    return vec4f(min(col, vec3f(1.0)), 1.0);
}
)WGSL";

struct GlobeParams {
  std::array<std::array<float, 4>, 3> view;
  Mat4x4<float> projection;
  std::array<float, 4> core;
  std::array<float, 4> rim;
};

struct GlobeState {
  wgpu::RenderPipeline pipeline;
  uint32_t samples = 0;
  wgpu::Buffer vertices;
  uint32_t vertexCount = 0;
  uint32_t lanternFirst = 0;  // the lanterns' glass from here on, drawn warm with lanternParams
  wgpu::Buffer swing;         // the swaying lanterns' glass, posed each frame
  uint64_t swingCapacity = 0;
  wgpu::Buffer params;
  wgpu::Buffer lanternParams;
  const RelightScene* scene = nullptr;
};
GlobeState g_globes;

void encode_props(const wgpu::RenderPassEncoder& pass, const Camera& camera, wgpu::Extent3D size, uint32_t samples,
                  bool motion) {
  const auto& scene = relight_scene();
  if (!has_props(scene) || !camera.hasView) return;
  if (g_props.scene != &scene) {
    auto mesh = scene.hasFire ? campfire_mesh(scene) : std::vector<PropVertex>{};
    for (const auto& l : scene.lamps) push_lamp_metal(mesh, V3{l[0], l[1], l[2]}, scene.lampRise);
    for (const auto& l : scene.wallLamps) push_wall_lamp_metal(mesh, l);
    std::vector<PropVertex> swaying;  // drawn posed, below
    for (const auto& l : scene.lanterns) push_lantern_metal(l[7] > 0.f ? swaying : mesh, mesh, l);
    for (const auto& l : scene.pathLanterns) push_path_lantern_metal(mesh, l);
    g_props.builtinCount = static_cast<uint32_t>(mesh.size());
    push_model_meshes(mesh, scene);
    const wgpu::BufferDescriptor descriptor{
        .label = "Reimagined props",
        .usage = wgpu::BufferUsage::Vertex | wgpu::BufferUsage::CopyDst,
        .size = (mesh.size() * sizeof(PropVertex) + 3) & ~size_t{3},
    };
    g_props.vertices = g_device.CreateBuffer(&descriptor);
    g_queue.WriteBuffer(g_props.vertices, 0, mesh.data(), mesh.size() * sizeof(PropVertex));
    g_props.indices = make_model_indices(scene);
    g_props.modelTextures = make_model_textures(scene);
    g_props.scene = &scene;
  }
  if (!g_props.modelSampler) {
    const wgpu::SamplerDescriptor sampler{
        .label = "Reimagined model textures",
        .addressModeU = wgpu::AddressMode::Repeat,
        .addressModeV = wgpu::AddressMode::Repeat,
        .magFilter = wgpu::FilterMode::Linear,
        .minFilter = wgpu::FilterMode::Linear,
        .mipmapFilter = wgpu::MipmapFilterMode::Linear,
        .maxAnisotropy = 8,
    };
    g_props.modelSampler = g_device.CreateSampler(&sampler);
  }
  const auto format = webgpu::g_graphicsConfig.surfaceConfiguration.format;
  if (!g_props.pipeline || g_props.samples != samples || g_props.motion != motion) {
    wgpu::ShaderSourceWGSL wgsl{};
    wgsl.code = kPropsWgsl;
    const wgpu::ShaderModuleDescriptor moduleDescriptor{.nextInChain = &wgsl, .label = "Reimagined props"};
    const auto module = g_device.CreateShaderModule(&moduleDescriptor);
    const std::array attributes{
        wgpu::VertexAttribute{.format = wgpu::VertexFormat::Float32x3, .offset = 0, .shaderLocation = 0},
        wgpu::VertexAttribute{.format = wgpu::VertexFormat::Float32x3, .offset = 12, .shaderLocation = 1},
        wgpu::VertexAttribute{.format = wgpu::VertexFormat::Float32x2, .offset = 24, .shaderLocation = 2},
        wgpu::VertexAttribute{.format = wgpu::VertexFormat::Float32, .offset = 32, .shaderLocation = 3},
    };
    static_assert(sizeof(PropVertex) == 36, "props vertex layout");
    const ModelPlaceLayout places(4);
    const std::array layouts{
        wgpu::VertexBufferLayout{
            .arrayStride = sizeof(PropVertex), .attributeCount = attributes.size(), .attributes = attributes.data()},
        places.layout(),
    };
    const std::array targets{
        wgpu::ColorTargetState{.format = format,
                               .writeMask = wgpu::ColorWriteMask::Red | wgpu::ColorWriteMask::Green |
                                            wgpu::ColorWriteMask::Blue},
        wgpu::ColorTargetState{.format = wgpu::TextureFormat::RG16Float, .writeMask = wgpu::ColorWriteMask::None},
        wgpu::ColorTargetState{.format = wgpu::TextureFormat::R32Float, .writeMask = wgpu::ColorWriteMask::None},
        wgpu::ColorTargetState{.format = wgpu::TextureFormat::R8Unorm, .writeMask = wgpu::ColorWriteMask::None},
    };
    const wgpu::FragmentState fragment{.module = module,
                                       .entryPoint = "fs_props",
                                       .targetCount = motion ? targets.size() : 1,
                                       .targets = targets.data()};
    const wgpu::DepthStencilState depthStencil{
        .format = webgpu::g_graphicsConfig.depthFormat,
        .depthWriteEnabled = true,
        .depthCompare = gx::UseReversedZ ? wgpu::CompareFunction::GreaterEqual : wgpu::CompareFunction::LessEqual,
    };
    const wgpu::RenderPipelineDescriptor descriptor{
        .label = "Reimagined props",
        .vertex = {.module = module, .entryPoint = "vs_props", .bufferCount = layouts.size(), .buffers = layouts.data()},
        .primitive = {.topology = wgpu::PrimitiveTopology::TriangleList, .cullMode = wgpu::CullMode::None},
        .depthStencil = &depthStencil,
        .multisample = {.count = samples},
        .fragment = &fragment,
    };
    g_props.pipeline = g_device.CreateRenderPipeline(&descriptor);
    g_props.samples = samples;
    g_props.motion = motion;
  }
  if (!g_props.params) {
    const wgpu::BufferDescriptor descriptor{
        .label = "Reimagined props",
        .usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst,
        .size = sizeof(PropParams),
    };
    g_props.params = g_device.CreateBuffer(&descriptor);
  }
  PropParams params{};
  for (int r = 0; r < 3; ++r)
    for (int c = 0; c < 4; ++c) params.view[r][c] = camera.view[r * 4 + c];
  params.projection = camera.projection;
  params.wind[0] = stage_seconds();
  g_queue.WriteBuffer(g_props.params, 0, &params, sizeof(params));
  const std::array entries{
      wgpu::BindGroupEntry{.binding = 0, .buffer = g_props.params, .size = sizeof(PropParams)},
      wgpu::BindGroupEntry{.binding = 1, .textureView = g_props.modelTextures},
      wgpu::BindGroupEntry{.binding = 2, .sampler = g_props.modelSampler},
  };
  const wgpu::BindGroupDescriptor bindGroupDescriptor{
      .layout = g_props.pipeline.GetBindGroupLayout(0), .entryCount = entries.size(), .entries = entries.data()};
  const auto bindGroup = g_device.CreateBindGroup(&bindGroupDescriptor);
  const auto& vp = camera.viewport;
  pass.SetViewport(vp.left, vp.top, vp.width, vp.height, gx::UseReversedZ ? 1.f - vp.zfar : vp.znear,
                   gx::UseReversedZ ? 1.f - vp.znear : vp.zfar);
  const auto left = static_cast<uint32_t>(std::clamp(vp.left, 0.f, static_cast<float>(size.width)));
  const auto top = static_cast<uint32_t>(std::clamp(vp.top, 0.f, static_cast<float>(size.height)));
  const auto right = static_cast<uint32_t>(std::clamp(vp.left + vp.width, 0.f, static_cast<float>(size.width)));
  const auto bottom = static_cast<uint32_t>(std::clamp(vp.top + vp.height, 0.f, static_cast<float>(size.height)));
  if (right <= left || bottom <= top) return;
  pass.SetScissorRect(left, top, right - left, bottom - top);
  // The models this view can see, one instanced draw for each mesh.
  std::array<std::array<float, 4>, 4> clip;
  const Vec4<float>* const columns[4] = {&camera.projection.m0, &camera.projection.m1, &camera.projection.m2,
                                         &camera.projection.m3};
  for (int r = 0; r < 4; ++r)
    for (int c = 0; c < 4; ++c) clip[r][c] = columns[r]->m[c];  // vec4f(mv, 1) * proj: row r is its column r
  static ModelDraws draws;
  models_in_view(scene, side_planes(camera.view, clip), nullptr, draws);
  write_dynamic(g_props.places, g_props.placeCapacity, draws.places.data(), draws.places.size() * sizeof(ModelPlace),
                "Reimagined model places");
  pass.SetPipeline(g_props.pipeline);
  pass.SetBindGroup(0, bindGroup);
  pass.SetVertexBuffer(0, g_props.vertices);
  pass.SetVertexBuffer(1, g_props.places);
  if (g_props.builtinCount > 0) pass.Draw(g_props.builtinCount);
  if (g_props.indices && !draws.runs.empty()) pass.SetIndexBuffer(g_props.indices, wgpu::IndexFormat::Uint32);
  for (const auto& run : draws.runs) {
    const auto& mesh = scene.modelMeshes[run[0]];
    pass.DrawIndexed(mesh.count, run[2], mesh.first, static_cast<int32_t>(g_props.builtinCount + mesh.firstVertex),
                     run[1]);
  }
  if (!swing_parts(scene).lanterns.empty()) {
    std::vector<PropVertex> swung;
    swung_lanterns(scene, stage_seconds(), &swung, false, nullptr);
    write_dynamic(g_props.swing, g_props.swingCapacity, swung.data(), swung.size() * sizeof(PropVertex),
                  "Reimagined swaying lanterns");
    pass.SetVertexBuffer(0, g_props.swing);
    pass.Draw(static_cast<uint32_t>(swung.size()));
  }
}



// ---- The props into the moon's shadow map (lamp posts and globes, the campfire's logs and rocks): depth only, written
// the way the game's draws are there (the shadow matrix is their projection, the whole map their viewport).
constexpr char kPropShadowWgsl[] = R"WGSL(
struct PropShadow {
    view0: vec4f,
    view1: vec4f,
    view2: vec4f,
    shadow: array<vec4f, 4>,
    wind: vec4f,  // x: the stage's clock, seconds
};
@group(0) @binding(0) var<uniform> ps: PropShadow;

// The same as the props' (kPropsWgsl), so a swaying model's shadow sways with it.
fn sway_offset(s: vec3f, t: f32) -> vec3f {
    let a = t * s.z + s.y;
    return vec3f(s.x * sin(a), 0.0, s.x * 0.55 * sin(a * 0.73 + s.y * 2.1));
}
// A model's vertex in the world: scaled, turned by its yaw and stood at its place, swaying with its height (place:
// where it stands and its scale; turn: cos and sin of its yaw, how far its top sways, 1 / its mesh's height; wind:
// the sway's phase and angular speed). The lamps and the campfire come with a place that changes nothing.
fn placed(p: vec3f, place: vec4f, turn: vec4f, wind: vec4f, t: f32) -> vec3f {
    let l = p * place.w;
    let h = clamp(p.y * turn.w, 0.0, 1.0);
    return place.xyz + vec3f(l.x * turn.x + l.z * turn.y, l.y, l.z * turn.x - l.x * turn.y)
        + sway_offset(vec3f(turn.z * h * h, wind.x, wind.y), t);
}

@vertex
fn vs_prop_shadow(@location(0) p: vec3f, @location(1) place: vec4f, @location(2) turn: vec4f,
                  @location(3) wind: vec4f) -> @builtin(position) vec4f {
    let w = vec4f(placed(p, place, turn, wind, ps.wind.x), 1.0);
    let mv = vec4f(dot(ps.view0, w), dot(ps.view1, w), dot(ps.view2, w), 1.0);
    return vec4f(dot(ps.shadow[0], mv), dot(ps.shadow[1], mv), dot(ps.shadow[2], mv), dot(ps.shadow[3], mv));
}
)WGSL";

struct PropShadowParams {
  std::array<std::array<float, 4>, 3> view;
  std::array<std::array<float, 4>, 4> shadow;
  std::array<float, 4> wind{};
};
// The shadow passes' vertices: the position alone, 3 floats each.
constexpr uint32_t kPropShadowFloats = 3;
void push_shadow_vertex(std::vector<float>& out, const PropVertex& v) { out.insert(out.end(), v.pos, v.pos + 3); }

struct PropShadowState {
  wgpu::RenderPipeline pipeline;
  uint32_t samples = 0;
  wgpu::Buffer vertices;  // positions only: the lamps and the campfire (world space), then every model mesh
  uint32_t vertexCount = 0;
  uint32_t builtinCount = 0;  // how many vertices before the meshes
  wgpu::Buffer indices;       // the meshes' triangles (make_model_indices)
  // Each map's ModelPlaces this frame (the moon's, then each lamp map's): the models that can cast into it.
  std::array<wgpu::Buffer, 1 + kMaxLampShadows> places;
  std::array<uint64_t, 1 + kMaxLampShadows> placeCapacity{};
  std::vector<std::pair<uint32_t, uint32_t>> lampRanges;  // each lamp's vertices (first, count), in lamp order
  wgpu::Buffer swing;  // the swaying lanterns, posed each frame
  uint64_t swingCapacity = 0;
  std::array<wgpu::Buffer, 1 + kMaxLampShadows> params;  // the moon's, then each lamp map's
  const RelightScene* scene = nullptr;
};
PropShadowState g_propShadow;

void encode_props_shadow(const wgpu::CommandEncoder& encoder, const wgpu::TextureView& depth, const Camera& camera,
                         uint32_t samples, int lampSlot) {
  const auto& scene = relight_scene();
  if (!relighting() || !has_props(scene) || !camera.hasView) return;
  if (lampSlot < 0 ? !camera.hasShadow
                   : static_cast<uint32_t>(lampSlot) >= camera.lampShadowCount || !(camera.lampShadowDue & (1u << lampSlot)))
    return;
  if (g_propShadow.scene != &scene) {
    auto mesh = scene.hasFire ? campfire_mesh(scene) : std::vector<PropVertex>{};
    g_propShadow.lampRanges.clear();
    for (const auto& l : scene.lamps) {
      const auto first = static_cast<uint32_t>(mesh.size());
      const V3 g{l[0], l[1], l[2]};
      push_lamp_metal(mesh, g, scene.lampRise);
      std::vector<std::array<float, 2>> globe;
      for (int i = 0; i <= 8; ++i) {
        const float t = i / 8.f;
        globe.push_back({kLampGlobeBottom + t * (kLampGlobeTop - kLampGlobeBottom), lamp_globe_radius(t)});
      }
      push_lathe(mesh, v_add(g, V3{0.f, scene.lampRise, 0.f}), globe, 12, V3{});
      g_propShadow.lampRanges.emplace_back(first, static_cast<uint32_t>(mesh.size()) - first);
    }
    for (const auto& l : scene.wallLamps) {  // after the lamps' ranges: they cast shadows, have no maps of their own
      push_wall_lamp_metal(mesh, l);
      std::vector<std::array<float, 2>> globe;
      for (int i = 0; i <= 8; ++i) {
        const float t = i / 8.f;
        globe.push_back({kWallGlobeBottom + t * kWallGlobeScale * (kLampGlobeTop - kLampGlobeBottom),
                         kWallGlobeScale * lamp_globe_radius(t)});
      }
      push_lathe(mesh, wall_frame(l).axis(), globe, 12, V3{});
    }
    std::vector<PropVertex> swaying;  // posed each time, below
    for (const auto& l : scene.lanterns) {  // the same: shadows from the lamps and the moon, no maps of their own
      const bool sways = l[7] > 0.f;
      push_lantern_metal(sways ? swaying : mesh, mesh, l);
      if (!sways) push_lantern_glass_solid(mesh, l);
    }
    for (const auto& l : scene.pathLanterns) {
      push_path_lantern_metal(mesh, l);
      push_path_lantern_glass_solid(mesh, l);
    }
    g_propShadow.builtinCount = static_cast<uint32_t>(mesh.size());
    push_model_meshes(mesh, scene);  // the models too: shadows from the moon and the lamps near them
    std::vector<float> positions;
    positions.reserve(mesh.size() * kPropShadowFloats);
    for (const auto& v : mesh) push_shadow_vertex(positions, v);
    const wgpu::BufferDescriptor descriptor{
        .label = "Reimagined prop shadows",
        .usage = wgpu::BufferUsage::Vertex | wgpu::BufferUsage::CopyDst,
        .size = positions.size() * sizeof(float),
    };
    g_propShadow.vertices = g_device.CreateBuffer(&descriptor);
    g_queue.WriteBuffer(g_propShadow.vertices, 0, positions.data(), positions.size() * sizeof(float));
    g_propShadow.indices = make_model_indices(scene);
    g_propShadow.vertexCount = static_cast<uint32_t>(mesh.size());
    g_propShadow.scene = &scene;
  }
  if (g_propShadow.vertexCount == 0) return;
  if (!g_propShadow.pipeline || g_propShadow.samples != samples) {
    wgpu::ShaderSourceWGSL wgsl{};
    wgsl.code = kPropShadowWgsl;
    const wgpu::ShaderModuleDescriptor moduleDescriptor{.nextInChain = &wgsl, .label = "Reimagined prop shadows"};
    const auto module = g_device.CreateShaderModule(&moduleDescriptor);
    const std::array attributes{
        wgpu::VertexAttribute{.format = wgpu::VertexFormat::Float32x3, .offset = 0, .shaderLocation = 0},
    };
    const ModelPlaceLayout places(1);
    const std::array layouts{
        wgpu::VertexBufferLayout{.arrayStride = kPropShadowFloats * sizeof(float),
                                 .attributeCount = attributes.size(),
                                 .attributes = attributes.data()},
        places.layout(),
    };
    const wgpu::DepthStencilState depthStencil{
        .format = webgpu::g_graphicsConfig.depthFormat,
        .depthWriteEnabled = true,
        .depthCompare = gx::UseReversedZ ? wgpu::CompareFunction::GreaterEqual : wgpu::CompareFunction::LessEqual,
    };
    const wgpu::RenderPipelineDescriptor descriptor{
        .label = "Reimagined prop shadows",
        .vertex = {.module = module,
                   .entryPoint = "vs_prop_shadow",
                   .bufferCount = layouts.size(),
                   .buffers = layouts.data()},
        .primitive = {.topology = wgpu::PrimitiveTopology::TriangleList, .cullMode = wgpu::CullMode::None},
        .depthStencil = &depthStencil,
        .multisample = {.count = samples},
    };
    g_propShadow.pipeline = g_device.CreateRenderPipeline(&descriptor);
    g_propShadow.samples = samples;
  }
  auto& buffer = g_propShadow.params[lampSlot + 1];
  if (!buffer) {
    const wgpu::BufferDescriptor descriptor{
        .label = "Reimagined prop shadows",
        .usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst,
        .size = sizeof(PropShadowParams),
    };
    buffer = g_device.CreateBuffer(&descriptor);
  }
  PropShadowParams params{};
  for (int r = 0; r < 3; ++r)
    for (int c = 0; c < 4; ++c) params.view[r][c] = camera.view[r * 4 + c];
  const auto& matrix = lampSlot < 0 ? camera.shadow : camera.lampShadow[lampSlot];
  for (int r = 0; r < 4; ++r)
    for (int c = 0; c < 4; ++c) params.shadow[r][c] = matrix[r * 4 + c];
  params.wind[0] = stage_seconds();
  g_queue.WriteBuffer(buffer, 0, &params, sizeof(params));
  const wgpu::BindGroupEntry entry{.binding = 0, .buffer = buffer, .size = sizeof(PropShadowParams)};
  const wgpu::BindGroupDescriptor bindGroupDescriptor{
      .layout = g_propShadow.pipeline.GetBindGroupLayout(0), .entryCount = 1, .entries = &entry};
  const auto bindGroup = g_device.CreateBindGroup(&bindGroupDescriptor);
  const wgpu::RenderPassDepthStencilAttachment depthAttachment{
      .view = depth, .depthLoadOp = wgpu::LoadOp::Load, .depthStoreOp = wgpu::StoreOp::Store};
  const wgpu::RenderPassDescriptor passDescriptor{
      .label = "Reimagined prop shadows", .colorAttachmentCount = 0, .depthStencilAttachment = &depthAttachment};
  const auto pass = encoder.BeginRenderPass(&passDescriptor);
  // The models that can cast into this map: inside its sides, and for a lamp's within its light (what is farther
  // from the lamp than its light reaches shades nothing it lights).
  std::array<std::array<float, 4>, 4> clip;
  for (int r = 0; r < 4; ++r)
    for (int c = 0; c < 4; ++c) clip[r][c] = matrix[r * 4 + c];
  float lampLight[4] = {};
  if (lampSlot >= 0) {
    const auto& light = scene.lights[camera.lampShadowLight[lampSlot]];
    std::copy(light.pos, light.pos + 3, lampLight);
    lampLight[3] = light.radius * scene.radiusScale;
  }
  static ModelDraws draws;
  models_in_view(scene, side_planes(camera.view, clip), lampSlot >= 0 ? lampLight : nullptr, draws);
  write_dynamic(g_propShadow.places[lampSlot + 1], g_propShadow.placeCapacity[lampSlot + 1], draws.places.data(),
                draws.places.size() * sizeof(ModelPlace), "Reimagined model shadow places");
  pass.SetPipeline(g_propShadow.pipeline);
  pass.SetBindGroup(0, bindGroup);
  pass.SetVertexBuffer(0, g_propShadow.vertices);
  pass.SetVertexBuffer(1, g_propShadow.places[lampSlot + 1]);
  // A lamp's own post and globe stay out of its map (its light comes from the whole globe, round its fitter).
  std::pair<uint32_t, uint32_t> own{g_propShadow.builtinCount, 0};
  if (lampSlot >= 0) {
    const auto& light = scene.lights[camera.lampShadowLight[lampSlot]];
    for (size_t i = 0; i < scene.lamps.size() && i < g_propShadow.lampRanges.size(); ++i) {
      if (scene.lamps[i][0] == light.pos[0] && scene.lamps[i][2] == light.pos[2]) own = g_propShadow.lampRanges[i];
    }
  }
  if (own.first > 0) pass.Draw(own.first);
  const uint32_t after = own.first + own.second;
  if (after < g_propShadow.builtinCount) pass.Draw(g_propShadow.builtinCount - after, 1, after);
  if (g_propShadow.indices && !draws.runs.empty())
    pass.SetIndexBuffer(g_propShadow.indices, wgpu::IndexFormat::Uint32);
  for (const auto& run : draws.runs) {
    const auto& mesh = scene.modelMeshes[run[0]];
    pass.DrawIndexed(mesh.count, run[2], mesh.first,
                     static_cast<int32_t>(g_propShadow.builtinCount + mesh.firstVertex), run[1]);
  }
  if (!swing_parts(scene).lanterns.empty()) {
    // The swaying lanterns as they hang now (the same pose for every map this frame: the buffer's last write wins).
    std::vector<PropVertex> swung;
    swung_lanterns(scene, stage_seconds(), &swung, true, nullptr);
    std::vector<float> positions;
    positions.reserve(swung.size() * kPropShadowFloats);
    for (const auto& v : swung) push_shadow_vertex(positions, v);
    write_dynamic(g_propShadow.swing, g_propShadow.swingCapacity, positions.data(), positions.size() * sizeof(float),
                  "Reimagined swaying lantern shadows");
    pass.SetVertexBuffer(0, g_propShadow.swing);
    pass.Draw(static_cast<uint32_t>(swung.size()));
  }
  pass.End();
}

bool lamps_wanted(const Camera& camera) noexcept {
  return relighting() && has_lamps(relight_scene()) && camera.hasView;
}

void encode_lamp_glow(const wgpu::RenderPassEncoder& pass, const Camera& camera, wgpu::Extent3D size,
                      uint32_t samples) {
  if (!lamps_wanted(camera)) return;
  const auto& scene = relight_scene();
  if (g_globes.scene != &scene) {
    std::vector<GlobeVertex> mesh;
    for (const auto& l : scene.lamps) push_lamp_globe(mesh, V3{l[0], l[1] + scene.lampRise, l[2]});
    for (const auto& l : scene.wallLamps) push_wall_lamp_globe(mesh, l);
    g_globes.lanternFirst = static_cast<uint32_t>(mesh.size());
    for (const auto& l : scene.lanterns)
      if (l[7] <= 0.f) push_lantern_glass(mesh, l);  // a swaying one's is posed each frame, below
    for (const auto& l : scene.pathLanterns) push_path_lantern_glass(mesh, l);
    const wgpu::BufferDescriptor descriptor{
        .label = "Reimagined lamp globes",
        .usage = wgpu::BufferUsage::Vertex | wgpu::BufferUsage::CopyDst,
        .size = (mesh.size() * sizeof(GlobeVertex) + 3) & ~size_t{3},
    };
    g_globes.vertices = g_device.CreateBuffer(&descriptor);
    g_queue.WriteBuffer(g_globes.vertices, 0, mesh.data(), mesh.size() * sizeof(GlobeVertex));
    g_globes.vertexCount = static_cast<uint32_t>(mesh.size());
    g_globes.scene = &scene;
  }
  if (!g_globes.pipeline || g_globes.samples != samples) {
    wgpu::ShaderSourceWGSL wgsl{};
    wgsl.code = kGlobeWgsl;
    const wgpu::ShaderModuleDescriptor moduleDescriptor{.nextInChain = &wgsl, .label = "Reimagined lamp globes"};
    const auto module = g_device.CreateShaderModule(&moduleDescriptor);
    const std::array attributes{
        wgpu::VertexAttribute{.format = wgpu::VertexFormat::Float32x3, .offset = 0, .shaderLocation = 0},
        wgpu::VertexAttribute{.format = wgpu::VertexFormat::Float32x3, .offset = 12, .shaderLocation = 1},
        wgpu::VertexAttribute{.format = wgpu::VertexFormat::Float32x2, .offset = 24, .shaderLocation = 2},
    };
    const wgpu::VertexBufferLayout layout{
        .arrayStride = sizeof(GlobeVertex), .attributeCount = attributes.size(), .attributes = attributes.data()};
    const wgpu::ColorTargetState target{
        .format = webgpu::g_graphicsConfig.surfaceConfiguration.format,
        .writeMask = wgpu::ColorWriteMask::Red | wgpu::ColorWriteMask::Green | wgpu::ColorWriteMask::Blue,
    };
    const wgpu::FragmentState fragment{.module = module, .entryPoint = "fs_globe", .targetCount = 1, .targets = &target};
    const wgpu::DepthStencilState depthStencil{
        .format = webgpu::g_graphicsConfig.depthFormat,
        .depthWriteEnabled = true,
        .depthCompare = gx::UseReversedZ ? wgpu::CompareFunction::GreaterEqual : wgpu::CompareFunction::LessEqual,
    };
    const wgpu::RenderPipelineDescriptor descriptor{
        .label = "Reimagined lamp globes",
        .vertex = {.module = module, .entryPoint = "vs_globe", .bufferCount = 1, .buffers = &layout},
        .primitive = {.topology = wgpu::PrimitiveTopology::TriangleList, .cullMode = wgpu::CullMode::None},
        .depthStencil = &depthStencil,
        .multisample = {.count = samples},
        .fragment = &fragment,
    };
    g_globes.pipeline = g_device.CreateRenderPipeline(&descriptor);
    g_globes.samples = samples;
  }
  for (auto* buffer : {&g_globes.params, &g_globes.lanternParams}) {
    if (*buffer) continue;
    const wgpu::BufferDescriptor descriptor{
        .label = "Reimagined lamp globes",
        .usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst,
        .size = sizeof(GlobeParams),
    };
    *buffer = g_device.CreateBuffer(&descriptor);
  }
  GlobeParams params{};
  for (int r = 0; r < 3; ++r)
    for (int c = 0; c < 4; ++c) params.view[r][c] = camera.view[r * 4 + c];
  params.projection = camera.projection;
  params.core = {0.86f, 1.f, 1.f, 1.f};
  for (int c = 0; c < 3; ++c) params.rim[c] = scene.lampColor[c] * 0.8f;
  g_queue.WriteBuffer(g_globes.params, 0, &params, sizeof(params));
  // The lanterns' glass: a candle-warm white where it faces the camera, the lantern colour toward its edges.
  params.core = {1.f, 0.93f, 0.72f, 1.f};
  for (int c = 0; c < 3; ++c) params.rim[c] = scene.lanternColor[c] * 0.85f;
  g_queue.WriteBuffer(g_globes.lanternParams, 0, &params, sizeof(params));
  const auto bind = [&](const wgpu::Buffer& buffer) {
    const wgpu::BindGroupEntry entry{.binding = 0, .buffer = buffer, .size = sizeof(GlobeParams)};
    const wgpu::BindGroupDescriptor bindGroupDescriptor{
        .layout = g_globes.pipeline.GetBindGroupLayout(0), .entryCount = 1, .entries = &entry};
    return g_device.CreateBindGroup(&bindGroupDescriptor);
  };
  const auto bindGroup = bind(g_globes.params);
  const auto& vp = camera.viewport;
  const auto left = static_cast<uint32_t>(std::clamp(vp.left, 0.f, static_cast<float>(size.width)));
  const auto top = static_cast<uint32_t>(std::clamp(vp.top, 0.f, static_cast<float>(size.height)));
  const auto right = static_cast<uint32_t>(std::clamp(vp.left + vp.width, 0.f, static_cast<float>(size.width)));
  const auto bottom = static_cast<uint32_t>(std::clamp(vp.top + vp.height, 0.f, static_cast<float>(size.height)));
  if (right <= left || bottom <= top) return;
  pass.SetViewport(vp.left, vp.top, vp.width, vp.height, gx::UseReversedZ ? 1.f - vp.zfar : vp.znear,
                   gx::UseReversedZ ? 1.f - vp.znear : vp.zfar);
  pass.SetScissorRect(left, top, right - left, bottom - top);
  pass.SetPipeline(g_globes.pipeline);
  pass.SetVertexBuffer(0, g_globes.vertices);
  if (g_globes.lanternFirst > 0) {
    pass.SetBindGroup(0, bindGroup);
    pass.Draw(g_globes.lanternFirst);
  }
  const bool swaying = !swing_parts(scene).lanterns.empty();
  if (g_globes.vertexCount > g_globes.lanternFirst || swaying) pass.SetBindGroup(0, bind(g_globes.lanternParams));
  if (g_globes.vertexCount > g_globes.lanternFirst)
    pass.Draw(g_globes.vertexCount - g_globes.lanternFirst, 1, g_globes.lanternFirst);
  if (swaying) {
    std::vector<GlobeVertex> swung;
    swung_lanterns(scene, stage_seconds(), nullptr, false, &swung);
    write_dynamic(g_globes.swing, g_globes.swingCapacity, swung.data(), swung.size() * sizeof(GlobeVertex),
                  "Reimagined swaying lantern glass");
    pass.SetVertexBuffer(0, g_globes.swing);
    pass.Draw(static_cast<uint32_t>(swung.size()));
  }
}

bool sky_wanted(const Camera& camera) noexcept {
  return relighting() && (relight_scene().hasSky || has_props(relight_scene())) &&
         camera.hasView;
}

void encode_sky_only(const wgpu::RenderPassEncoder& pass, const Camera& camera, wgpu::Extent3D size,
                     uint32_t samples, bool motion);

void encode_sky(const wgpu::RenderPassEncoder& pass, const Camera& camera, wgpu::Extent3D size, uint32_t samples,
                bool motion) {
  if (!sky_wanted(camera)) return;
  if (relight_scene().hasSky) encode_sky_only(pass, camera, size, samples, motion);
  encode_props(pass, camera, size, samples, motion);
}

void encode_sky_only(const wgpu::RenderPassEncoder& pass, const Camera& camera, wgpu::Extent3D size,
                     uint32_t samples, bool motion) {
  const auto& scene = relight_scene();
  const auto format = webgpu::g_graphicsConfig.surfaceConfiguration.format;
  if (!g_sky.pipeline || g_sky.samples != samples || g_sky.motion != motion || g_sky.format != format) {
    wgpu::ShaderSourceWGSL wgsl{};
    wgsl.code = kSkyWgsl;
    const wgpu::ShaderModuleDescriptor moduleDescriptor{.nextInChain = &wgsl, .label = "Relight sky"};
    const auto module = g_device.CreateShaderModule(&moduleDescriptor);
    // The EFB pass's targets: the EFB (colour only, never its alpha) and, with motion vectors, three it leaves alone.
    const std::array targets{
        wgpu::ColorTargetState{.format = format,
                               .writeMask = wgpu::ColorWriteMask::Red | wgpu::ColorWriteMask::Green |
                                            wgpu::ColorWriteMask::Blue},
        wgpu::ColorTargetState{.format = wgpu::TextureFormat::RG16Float, .writeMask = wgpu::ColorWriteMask::None},
        wgpu::ColorTargetState{.format = wgpu::TextureFormat::R32Float, .writeMask = wgpu::ColorWriteMask::None},
        wgpu::ColorTargetState{.format = wgpu::TextureFormat::R8Unorm, .writeMask = wgpu::ColorWriteMask::None},
    };
    const wgpu::FragmentState fragment{
        .module = module, .entryPoint = "fs_sky", .targetCount = motion ? targets.size() : 1, .targets = targets.data()};
    const wgpu::DepthStencilState depthStencil{
        .format = webgpu::g_graphicsConfig.depthFormat,
        .depthWriteEnabled = false,
        .depthCompare = wgpu::CompareFunction::Always,
    };
    const wgpu::RenderPipelineDescriptor descriptor{
        .label = "Relight sky",
        .vertex = {.module = module, .entryPoint = "vs_main"},
        .primitive = {.topology = wgpu::PrimitiveTopology::TriangleList},
        .depthStencil = &depthStencil,
        .multisample = {.count = samples},
        .fragment = &fragment,
    };
    g_sky.pipeline = g_device.CreateRenderPipeline(&descriptor);
    g_sky.samples = samples;
    g_sky.motion = motion;
    g_sky.format = format;
  }
  if (!g_skyParams) {
    const wgpu::BufferDescriptor descriptor{
        .label = "Relight sky",
        .usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst,
        .size = sizeof(SkyParams),
    };
    g_skyParams = g_device.CreateBuffer(&descriptor);
  }
  // View direction to world: R^T (the view matrix's rotation, rows).
  const auto& v = camera.view;
  SkyParams p{};
  for (int i = 0; i < 3; ++i) p.v[i] = {v[0 + i], v[4 + i], v[8 + i], 0.f};
  const auto& P = camera.projection;
  p.v[3] = {1.f / P.m0.m[0], 1.f / P.m1.m[1], P.m0.m[2], P.m1.m[2]};
  const auto& vp = camera.viewport;
  p.v[4] = {vp.left, vp.top, vp.width, vp.height};
  const bool moonPicture = camera.moonTexture && camera.moonTexture->sampleTextureView;
  p.v[5] = {scene.skyZenith[0], scene.skyZenith[1], scene.skyZenith[2], moonPicture ? 1.f : 0.f};
  p.v[6] = {scene.skyHorizon[0], scene.skyHorizon[1], scene.skyHorizon[2], 0.f};
  const float radius = scene.hasMoon ? scene.moonRadiusDeg * 3.14159265f / 180.f : 0.f;
  p.v[7] = {scene.moonDir[0], scene.moonDir[1], scene.moonDir[2], radius};
  p.v[8] = {scene.moonDisc[0], scene.moonDisc[1], scene.moonDisc[2], scene.starDensity};
  constexpr float kDeg = 3.14159265f / 180.f;
  p.v[9] = {scene.mountainLow * kDeg, scene.mountainHigh * kDeg, scene.hasMountains ? 1.f : 0.f, 3.3f};
  p.v[10] = {scene.mountainColor[0], scene.mountainColor[1], scene.mountainColor[2], 0.f};
  g_queue.WriteBuffer(g_skyParams, 0, &p, sizeof(p));
  if (!g_skySampler) {
    const wgpu::SamplerDescriptor samplerDescriptor{
        .label = "Relight sky moon",
        .addressModeU = wgpu::AddressMode::ClampToEdge,
        .addressModeV = wgpu::AddressMode::ClampToEdge,
        .magFilter = wgpu::FilterMode::Linear,
        .minFilter = wgpu::FilterMode::Linear,
        .mipmapFilter = wgpu::MipmapFilterMode::Linear,
    };
    g_skySampler = g_device.CreateSampler(&samplerDescriptor);
    const wgpu::TextureDescriptor textureDescriptor{
        .label = "Relight sky no moon",
        .usage = wgpu::TextureUsage::TextureBinding,
        .size = {1, 1, 1},
        .format = wgpu::TextureFormat::RGBA8Unorm,
    };
    g_skyNoMoon = g_device.CreateTexture(&textureDescriptor);
    g_skyNoMoonView = g_skyNoMoon.CreateView();
  }
  const std::array entries{
      wgpu::BindGroupEntry{.binding = 0, .buffer = g_skyParams, .size = sizeof(SkyParams)},
      wgpu::BindGroupEntry{.binding = 1,
                           .textureView = moonPicture ? camera.moonTexture->sampleTextureView : g_skyNoMoonView},
      wgpu::BindGroupEntry{.binding = 2, .sampler = g_skySampler},
  };
  const wgpu::BindGroupDescriptor bindGroupDescriptor{
      .layout = g_sky.pipeline.GetBindGroupLayout(0), .entryCount = entries.size(), .entries = entries.data()};
  const auto bindGroup = g_device.CreateBindGroup(&bindGroupDescriptor);
  pass.SetViewport(0.f, 0.f, static_cast<float>(size.width), static_cast<float>(size.height), 0.f, 1.f);
  pass.SetPipeline(g_sky.pipeline);
  pass.SetBindGroup(0, bindGroup);
  pass.Draw(3);
}

wgpu::TextureView normal_target(wgpu::Extent3D size, uint32_t samples) {
  if (!g_normalTexture || g_normalSamples != samples || g_normalSize.width != size.width ||
      g_normalSize.height != size.height) {
    const wgpu::TextureDescriptor descriptor{
        .label = "Reimagined normals",
        .usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding,
        .size = {std::max(size.width, 1u), std::max(size.height, 1u), 1},
        .format = wgpu::TextureFormat::RGBA16Float,
        .sampleCount = samples,
    };
    g_normalTexture = g_device.CreateTexture(&descriptor);
    g_normalView = g_normalTexture.CreateView();
    g_normalSize = descriptor.size;
    g_normalSamples = samples;
  }
  return g_normalView;
}

const ShadowTargets& shadow_targets(uint32_t samples, bool motion) {
  const uint32_t size = relight_scene().shadowSize;
  if (g_shadowSamples != samples || g_shadowTargets.size != size) {
    g_shadowTextures = {};
    g_shadowTargets = {};
    g_shadowSamples = samples;
    g_shadowTargets.size = size;
  }
  const auto make = [&](size_t i, wgpu::TextureView& view, wgpu::TextureFormat format, bool sampled) {
    if (g_shadowTextures[i]) return;
    const wgpu::TextureDescriptor descriptor{
        .label = "Moon shadow map",
        .usage = wgpu::TextureUsage::RenderAttachment |
                 (sampled ? wgpu::TextureUsage::TextureBinding : wgpu::TextureUsage::None),
        .size = {size, size, 1},
        .format = format,
        .sampleCount = samples,
    };
    g_shadowTextures[i] = g_device.CreateTexture(&descriptor);
    view = g_shadowTextures[i].CreateView();
  };
  make(0, g_shadowTargets.depth, webgpu::g_graphicsConfig.depthFormat, true);
  make(1, g_shadowTargets.color, webgpu::g_graphicsConfig.surfaceConfiguration.format, false);
  if (motion) {
    make(2, g_shadowTargets.motion, wgpu::TextureFormat::RG16Float, false);
    make(3, g_shadowTargets.motionDepth, wgpu::TextureFormat::R32Float, false);
    make(4, g_shadowTargets.mark, wgpu::TextureFormat::R8Unorm, false);
  }
  return g_shadowTargets;
}
const LampShadowTargets& lamp_shadow_targets(uint32_t samples, bool motion) {
  const uint32_t size = relight_scene().lampShadowSize;
  if (g_lampShadowSamples != samples || g_lampShadowTargets.size != size) {
    g_lampShadowTextures = {};
    g_lampShadowTargets = {};
    g_lampShadowSamples = samples;
    g_lampShadowTargets.size = size;
    ++g_lampShadowGeneration;
  }
  const auto make = [&](size_t i, wgpu::TextureView& view, wgpu::TextureFormat format, bool sampled) {
    if (g_lampShadowTextures[i]) return;
    const wgpu::TextureDescriptor descriptor{
        .label = "Lamp shadow map",
        .usage = wgpu::TextureUsage::RenderAttachment |
                 (sampled ? wgpu::TextureUsage::TextureBinding : wgpu::TextureUsage::None),
        .size = {size, size, 1},
        .format = format,
        .sampleCount = samples,
    };
    g_lampShadowTextures[i] = g_device.CreateTexture(&descriptor);
    view = g_lampShadowTextures[i].CreateView();
  };
  for (uint32_t k = 0; k < kMaxLampShadows; ++k)
    make(k, g_lampShadowTargets.depth[k], webgpu::g_graphicsConfig.depthFormat, true);
  make(kMaxLampShadows, g_lampShadowTargets.color, webgpu::g_graphicsConfig.surfaceConfiguration.format, false);
  if (motion) {
    make(kMaxLampShadows + 1, g_lampShadowTargets.motion, wgpu::TextureFormat::RG16Float, false);
    make(kMaxLampShadows + 2, g_lampShadowTargets.motionDepth, wgpu::TextureFormat::R32Float, false);
    make(kMaxLampShadows + 3, g_lampShadowTargets.mark, wgpu::TextureFormat::R8Unorm, false);
  }
  return g_lampShadowTargets;
}

void note_solid_surface(HashType surface) noexcept { g_solidSurfaces.insert(surface); }
bool is_solid_surface(HashType surface) noexcept { return g_solidSurfaces.contains(surface); }

void set_ambient_occlusion(float strength) noexcept {
  g_aoStrength.store(std::isfinite(strength) ? std::clamp(strength, 0.f, 1.f) : 0.f, std::memory_order_relaxed);
}
float ambient_occlusion() noexcept { return g_aoStrength.load(std::memory_order_relaxed); }

void set_view(int mode) noexcept { g_viewMode.store(mode >= 0 && mode <= 7 ? mode : 0, std::memory_order_relaxed); }
int view() noexcept { return g_viewMode.load(std::memory_order_relaxed); }

void note_camera(const Mat4x4<float>& projection, const webgpu::Viewport& viewport) noexcept {
  g_camera.projection = projection;
  g_camera.viewport = viewport;
}
const Camera& camera() noexcept {
  const MatrixVote* best = nullptr;
  for (size_t i = 0; i < g_voteCount; ++i) {
    if (best == nullptr || g_votes[i].n > best->n) best = &g_votes[i];
  }
  g_camera.hasView = best != nullptr;
  if (best != nullptr) g_camera.view = best->m;
  const auto& scene = relight_scene();
  g_camera.hasShadow = g_camera.hasView && scene.hasMoon && scene.shadowRadius > 0.f;
  if (g_camera.hasShadow)
    g_camera.shadow = shadow_matrix(g_camera.view, scene.moonDir, scene.shadowRadius, scene.shadowSize);
  // The lamp maps planned at the frame's start (plan_lamp_shadows), with this frame's view.
  g_camera.lampShadowCount = 0;
  g_camera.lampShadowDue = 0;
  g_camera.lampShadowReady = 0;
  if (g_camera.hasView && relighting() && g_lampSlots.scene == &scene) {
    for (uint32_t k = 0; k < kMaxLampShadows; ++k) {
      const uint32_t light = g_lampSlots.light[k];
      g_camera.lampShadowLight[k] = light;
      if (light != kNoLampLight && light < scene.lights.size()) {
        g_camera.lampShadow[k] = lamp_shadow_matrix(g_camera.view, scene.lights[light].pos);
        g_camera.lampShadowCount = k + 1;
      }
    }
    g_camera.lampShadowDue = g_lampSlots.due;
    g_camera.lampShadowReady = g_lampSlots.ready;
  }
  // The moon's picture, looked up once per name (and again after a reload).
  static std::string s_moonName;
  static const RelightScene* s_moonScene = nullptr;
  static TextureHandle s_moon;
  static uint32_t s_moonSources = UINT32_MAX;
  if (relighting() && scene.hasSky &&
      (&scene != s_moonScene || scene.moonTexture != s_moonName ||
       (!s_moon && s_moonSources != texture_replacement::texture_source_generation()))) {
    s_moonScene = &scene;
    s_moonName = scene.moonTexture;
    s_moonSources = texture_replacement::texture_source_generation();
    s_moon = {};
    if (!s_moonName.empty()) {
      if (auto found = texture_replacement::find_replacement_by_name(s_moonName); found.has_value()) s_moon = *found;
      Log.info("Reimagined: moon texture {} {}", s_moonName, s_moon ? "found" : "not found (drawn disc instead)");
    }
  }
  g_camera.moonTexture = relighting() && scene.hasSky ? s_moon : TextureHandle{};
  g_camera.imageViews = 0;  // set on the passes' copies at the seal
  return g_camera;
}

Camera image_camera(const Camera& camera, int32_t image) noexcept {
  if (image < 0 || image >= static_cast<int32_t>(Camera::kMaxImageViews) || !camera.hasView ||
      !(camera.imageViews & (1u << image))) {
    return camera;
  }
  const auto& v = camera.view;
  const auto& w = camera.imageView[image];
  // The image's view space to the frame's: view x inverse(image view), both affine (rows of a 3x4).
  const float a = w[0], b = w[1], c = w[2], d = w[4], e = w[5], f = w[6], g = w[8], h = w[9], i = w[10];
  const float det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
  if (!std::isfinite(det) || std::fabs(det) < 1e-12f) return camera;
  const float r = 1.f / det;
  const std::array<float, 9> inv3{(e * i - f * h) * r, (c * h - b * i) * r, (b * f - c * e) * r,
                                   (f * g - d * i) * r, (a * i - c * g) * r, (c * d - a * f) * r,
                                   (d * h - e * g) * r, (b * g - a * h) * r, (a * e - b * d) * r};
  std::array<float, 16> inverse{};  // inverse(image view), rows of a 4x4
  for (int row = 0; row < 3; ++row) {
    for (int col = 0; col < 3; ++col) inverse[row * 4 + col] = inv3[row * 3 + col];
    inverse[row * 4 + 3] = -(inv3[row * 3] * w[3] + inv3[row * 3 + 1] * w[7] + inv3[row * 3 + 2] * w[11]);
  }
  inverse[15] = 1.f;
  std::array<float, 16> toFrame{};  // view x inverse
  for (int row = 0; row < 3; ++row)
    for (int col = 0; col < 4; ++col)
      toFrame[row * 4 + col] = v[row * 4] * inverse[col] + v[row * 4 + 1] * inverse[4 + col] +
                               v[row * 4 + 2] * inverse[8 + col] + (col == 3 ? v[row * 4 + 3] : 0.f);
  toFrame[15] = 1.f;
  const auto times = [&](const std::array<float, 16>& m) {
    std::array<float, 16> out{};
    for (int row = 0; row < 4; ++row)
      for (int col = 0; col < 4; ++col)
        for (int k = 0; k < 4; ++k) out[row * 4 + col] += m[row * 4 + k] * toFrame[k * 4 + col];
    return out;
  };
  Camera out = camera;
  out.view = w;
  if (out.hasShadow) out.shadow = times(camera.shadow);
  for (uint32_t k = 0; k < camera.lampShadowCount; ++k) out.lampShadow[k] = times(camera.lampShadow[k]);
  return out;
}

void encode(const wgpu::CommandEncoder& encoder, const wgpu::TextureView& color, const wgpu::TextureView& depth,
            wgpu::Extent3D size, uint32_t samples, const Camera& camera) {
  const int mode = view();
  const float strength = ambient_occlusion();
  const int ink = ink_outlines();
  const bool relight = relighting() && camera.hasView;
  if ((mode == 0 && strength <= 0.f && ink == 0 && !relight) || !color || !depth || size.width == 0 ||
      size.height == 0) {
    return;
  }
  // Without a camera that can be inverted (no perspective draw has written depth yet) no position can be worked out,
  // so nothing that reads the depth runs: it would ink or shade from nonsense. The tint view reads none.
  const auto inverseProjection = inverse(camera.projection);
  if (!inverseProjection && mode != 1) {
    return;
  }
  // The view shows the Bold lines when the setting is off.
  const int inkLevel = ink != 0 ? ink : 2;
  ZoneScoped;
  build_pipelines(webgpu::g_graphicsConfig.surfaceConfiguration.format, samples);
  if (!g_params) {
    const wgpu::BufferDescriptor descriptor{
        .label = "Scene stage parameters",
        .usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst,
        .size = sizeof(Params),
    };
    g_params = g_device.CreateBuffer(&descriptor);
  }
  const wgpu::Extent3D half{std::max(1u, (size.width + 1) / 2), std::max(1u, (size.height + 1) / 2), 1};
  const auto& vp = camera.viewport;
  // The viewport's depth range, as common.cpp applies it (reversed Z flips it).
  const float minDepth = gx::UseReversedZ ? 1.f - vp.zfar : vp.znear;
  const float maxDepth = gx::UseReversedZ ? 1.f - vp.znear : vp.zfar;
  const Params params{
      .inverseProjection = inverseProjection.value_or(Mat4x4<float>{}),
      .projection = camera.projection,
      .viewport = {vp.left, vp.top, std::max(vp.width, 1.f), std::max(vp.height, 1.f)},
      .depthMap = {minDepth, maxDepth - minDepth != 0.f ? maxDepth - minDepth : 1.f, 0.f, 0.f},
      .sizes = {static_cast<float>(size.width), static_cast<float>(size.height), static_cast<float>(half.width),
                static_cast<float>(half.height)},
      .ao = {kAoRadius, kAoIntensity, kAoBias, strength},
      .ao2 = {kAoAngleBias, kAoNearFadeStart, kAoNearFadeEnd, 0.f},
      .misc = {static_cast<float>(mode), mode == 2 ? kDepthViewDistance : kAoMaxRadiusOfHeight, kAoFadeStart,
               kAoFadeEnd},
      .ink = {std::max(1.f, static_cast<float>(size.height) * kInkWidthOfHeight[inkLevel - 1]),
              kInkDarkness[inkLevel - 1], 0.f, kInkFadeStart},
      .ink2 = {kInkFadeEnd, 0.f, 0.f, 0.f},
  };
  g_queue.WriteBuffer(g_params, 0, &params, sizeof(params));
  if (relight || mode == 5 || mode == 6) {
    const auto& scene = relight_scene();
    const auto& v = camera.view;  // rows: view = R * world + t
    const auto toView = [&](const float* p, float w, float* out) {
      for (int r = 0; r < 3; ++r) out[r] = v[r * 4] * p[0] + v[r * 4 + 1] * p[1] + v[r * 4 + 2] * p[2] + v[r * 4 + 3] * w;
    };
    RelightParams rp{};
    if (scene.hasMoon) {
      toView(scene.moonDir, 0.f, rp.moonDir.data());
      rp.moonDir[3] = 1.f;
    }
    std::copy(scene.moonColor, scene.moonColor + 3, rp.moonColor.begin());
    rp.moonColor[3] = scene.moonShadowStrength;
    std::copy(scene.ambient, scene.ambient + 3, rp.ambient.begin());
    rp.info[0] = static_cast<float>(scene.lights.size());
    rp.info[1] = scene.fadeNear;
    rp.info[2] = scene.fadeFar;
    rp.info[3] = mode == 6 ? 1.f : mode == 7 ? 2.f : 0.f;
    lamp_shadow_targets(samples, false);  // bound even when the frame has none
    for (uint32_t k = 0; k < camera.lampShadowCount; ++k)
      for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) rp.lampShadow[k * 4 + r][c] = camera.lampShadow[k][r * 4 + c];
    rp.lampInfo = {static_cast<float>(scene.lampShadowSize), kLampShadowNear, scene.lampShadowBias,
                   kLampShadowTanHalf};
    shadow_targets(samples, false);  // the depth map is bound even when the frame has no shadows
    if (camera.hasShadow) {
      for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) rp.shadow[r][c] = camera.shadow[r * 4 + c];
      const float size = static_cast<float>(scene.shadowSize);
      rp.shadowInfo = {1.f, size, 6.f * scene.shadowRadius / size, scene.shadowBias / (2.f * kShadowDepth)};
    }
    const float now = stage_seconds();
    for (size_t i = 0; i < scene.lights.size(); ++i) {
      const auto& l = scene.lights[i];
      if (l.lantern >= 0 && static_cast<size_t>(l.lantern) < scene.lanterns.size()) {  // it sways with the glass
        const auto& lantern = scene.lanterns[l.lantern];
        const V3 at = lantern_swing(lantern, now).point(V3{lantern[0], lantern[1], lantern[2]});
        toView(at.data(), 1.f, rp.lights[i * 2].data());
      } else {
        toView(l.pos, 1.f, rp.lights[i * 2].data());
      }
      rp.lights[i * 2][3] = l.radius * scene.radiusScale;
      for (int c = 0; c < 3; ++c) rp.lights[i * 2 + 1][c] = l.color[c] * scene.pointIntensity;
      rp.lights[i * 2 + 1][3] = 0.f;
      for (uint32_t k = 0; k < camera.lampShadowCount; ++k)
        if (camera.lampShadowLight[k] == i && (camera.lampShadowReady & (1u << k)))
          rp.lights[i * 2 + 1][3] = static_cast<float>(k + 1);
    }
    if (scene.hasFire) {
      static const auto start = std::chrono::steady_clock::now();
      const float t = std::chrono::duration<float>(std::chrono::steady_clock::now() - start).count();
      const float flicker = 1.f + 0.12f * std::sin(t * 13.f) + 0.08f * std::sin(t * 7.3f + 1.f) +
                            0.06f * std::sin(t * 23.f + 2.f);
      toView(scene.firePos, 1.f, rp.firePos.data());
      rp.firePos[3] = 1.f;
      rp.fireInfo = {scene.fireSize, 0.f, t, flicker * scene.fireIntensity};
      const float up[3] = {0.f, 1.f, 0.f}, east[3] = {1.f, 0.f, 0.f};
      toView(up, 0.f, rp.fireUp.data());
      toView(east, 0.f, rp.fireEast.data());
      const size_t i = std::min(scene.lights.size(), kMaxRelightLights - 1);
      const float lightPos[3] = {scene.firePos[0], scene.firePos[1] + 0.6f * scene.fireSize / 0.6f,
                                 scene.firePos[2]};
      toView(lightPos, 1.f, rp.lights[i * 2].data());
      rp.lights[i * 2][3] = 8.f * scene.radiusScale;
      const float fireColor[3] = {1.f, 0.5f, 0.16f};
      for (int c = 0; c < 3; ++c) rp.lights[i * 2 + 1][c] = fireColor[c] * 1.6f * flicker * scene.fireIntensity;
      rp.info[0] = static_cast<float>(i + 1);
    }
    if (scene.hasBeacon) {
      const float turn = 6.2831853f * std::fmod(now / scene.beaconPeriod, 1.f);
      const float way[3] = {std::sin(turn), 0.f, std::cos(turn)};  // 0 = +z, a quarter turn later +x
      toView(scene.beaconPos, 1.f, rp.beaconPos.data());
      rp.beaconPos[3] = 1.f;
      toView(way, 0.f, rp.beaconDir.data());
      rp.beaconDir[3] = scene.beaconLength;
      rp.beaconInfo = {kBeaconRadius, kBeaconSpread, kBeaconSurface, kBeaconAir};
      std::copy(scene.beaconColor, scene.beaconColor + 3, rp.beaconColor.begin());
    }
    if (!g_relightParams) {
      const wgpu::BufferDescriptor descriptor{
          .label = "Scene stage relighting",
          .usage = wgpu::BufferUsage::Uniform | wgpu::BufferUsage::CopyDst,
          .size = sizeof(RelightParams),
      };
      g_relightParams = g_device.CreateBuffer(&descriptor);
    }
    g_queue.WriteBuffer(g_relightParams, 0, &rp, sizeof(rp));
    if (mode == 5 || mode == 6) {
      draw(encoder, Kind::RelightView, color, size, &depth, nullptr);
      return;
    }
    draw(encoder, Kind::Relight, color, size, &depth, nullptr);
    if (scene.hasFire || scene.hasBeacon) {  // the flame and embers, the beacon's beam: added light
      draw(encoder, Kind::Fire, color, size, &depth, nullptr);
      if (scene.hasFire && scene.fireMask) draw_fire_depth(encoder, depth, size);
    }
    if (lamps_wanted(camera)) {
      const wgpu::RenderPassColorAttachment attachment{
          .view = color, .loadOp = wgpu::LoadOp::Load, .storeOp = wgpu::StoreOp::Store};
      const wgpu::RenderPassDepthStencilAttachment depthAttachment{
          .view = depth, .depthLoadOp = wgpu::LoadOp::Load, .depthStoreOp = wgpu::StoreOp::Store};
      const wgpu::RenderPassDescriptor passDescriptor{
          .label = "Reimagined lamp globes",
          .colorAttachmentCount = 1,
          .colorAttachments = &attachment,
          .depthStencilAttachment = &depthAttachment,
      };
      const auto pass = encoder.BeginRenderPass(&passDescriptor);
      encode_lamp_glow(pass, camera, size, samples);
      pass.End();
    }
  }
  if (mode == 1) {
    draw(encoder, Kind::Tint, color, size, nullptr, nullptr);
    return;
  }
  if (mode == 2) {
    draw(encoder, Kind::Depth, color, size, &depth, nullptr);
    return;
  }
  if (mode == 4) {
    draw(encoder, Kind::InkView, color, size, &depth, nullptr);
    return;
  }
  if (strength > 0.f || mode == 3) {
    prepare_ao_targets(half.width, half.height);
    draw(encoder, Kind::Occlusion, g_aoTargets[0].view, half, &depth, nullptr);
    draw(encoder, Kind::BlurH, g_aoTargets[1].view, half, nullptr, &g_aoTargets[0].view);
    draw(encoder, Kind::BlurV, g_aoTargets[0].view, half, nullptr, &g_aoTargets[1].view);
    draw(encoder, mode == 3 ? Kind::AoView : Kind::Apply, color, size, &depth, &g_aoTargets[0].view);
    if (mode == 3) {
      return;
    }
  }
  if (ink != 0) {
    draw(encoder, Kind::Ink, color, size, &depth, nullptr);
  }
}

void release_unused_targets() noexcept {
  if (g_aoTargets[0].texture && ambient_occlusion() <= 0.f && view() != 3) {
    g_aoTargets = {};
  }
}

bool holds_targets() noexcept { return static_cast<bool>(g_aoTargets[0].texture); }

void shutdown() noexcept {
  g_pipelines = {};
  g_params = {};
  g_relightParams = {};
  g_sky = {};
  g_skyParams = {};
  g_props = {};
  g_globes = {};
  g_propShadow = {};
  g_skySampler = {};
  g_skyNoMoon = {};
  g_skyNoMoonView = {};
  g_shadowTextures = {};
  g_normalTexture = {};
  g_normalView = {};
  g_normalSamples = 0;
  g_shadowTargets = {};
  g_shadowSamples = 0;
  g_lampShadowTextures = {};
  g_lampShadowTargets = {};
  g_lampShadowSamples = 0;
  g_aoTargets = {};
}
} // namespace aurora::gfx::scene_stage
