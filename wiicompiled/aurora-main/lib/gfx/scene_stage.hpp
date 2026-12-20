#pragma once

#include "common.hpp"
#include "../webgpu/gpu.hpp"

#include <array>
#include <string>

namespace aurora::gfx::scene_stage {
// The scene stage: a point in each frame where the game's solid scene is finished and its see-through world draws
// (the world's second, blended pass, fog, particles, glow) have not been drawn yet, nor its HUD. Effects that belong
// to the solid scene run there, on the EFB's colour, reading its depth: ambient occlusion, later lighting.
//
// The game never marks that point, so it is taken from the cut-out modes' tails: when they are flushed (common.cpp
// flush_deferred_draws, or at the next copy or the frame's end), the cut-out fringes and the solid surfaces' second
// layers stay in the pass, the pass ends, the stage runs, and the see-through draws start a new pass that keeps the
// colour and depth. When a frame flushes more than once, the stage runs at the last flush. A frame with nothing held
// back (cut-out mode "game" or "cut", or nothing see-through or cut out) has no stage, and neither has a frame submitted
// in parts (common.cpp end_batch_impl): it shows without the stage's effects, otherwise the same.

// Whether anything uses the stage (its own effects, or the bloom: bloom.hpp): with nothing, the pass is not split and
// nothing is recorded.
bool wanted() noexcept;

// Solid surfaces the game draws a second time, see-through: its two-layer materials (the f001 dock house: the walls
// drawn solid, then the same draws again blended, depth test only). The second layer belongs to the solid surface, so
// it is drawn before the stage. A surface is its geometry and position matrix; the set is per frame (recording thread).
void begin_frame() noexcept;
void note_solid_surface(HashType surface) noexcept;
bool is_solid_surface(HashType surface) noexcept;

// Ambient occlusion: how much the solid scene is darkened where surfaces crowd each other (creases, corners, under
// things), 0 = off, 1 = full. Clamped to [0, 1]; takes effect at the next frame.
void set_ambient_occlusion(float strength) noexcept;
float ambient_occlusion() noexcept;

// Cartoon ink outlines on the solid scene: 0 off, 1 thin (silhouettes), 2 bold (thicker, and sharp creases too).
// Takes effect at the next frame.
void set_ink_outlines(int level) noexcept;
int ink_outlines() noexcept;

// Debug view (5 = the relighting's light alone, 6 = the moon's shadow alone): 0 off, 1 tint (everything drawn before the stage is tinted blue; what is drawn after keeps its colour),
// 2 depth (the solid scene's distance from the camera, near = white), 3 the ambient occlusion alone (white = none),
// 4 the ink outlines alone (black on white; Bold when the setting is off), all with what is drawn after the stage on
// top.
void set_view(int mode) noexcept;
int view() noexcept;

// The solid scene's camera: the effective projection and the render viewport of the last perspective draw that wrote
// depth. The stage turns depth back into positions with it.
struct Camera {
  Mat4x4<float> projection{};
  webgpu::Viewport viewport{0.f, 0.f, 1.f, 1.f, 0.f, 1.f};
  // Relighting experiment: the world-to-view matrix (rows of a 3x4), the position matrix most of this frame's solid
  // perspective draws use (the level is drawn in world space with the camera's view matrix).
  std::array<float, 12> view{};
  bool hasView = false;
  // Moon shadows: view space to the moon's shadow map's clip space (rows of a 4x4), when the frame has them.
  std::array<float, 16> shadow{};
  bool hasShadow = false;
  // Reimagined lamps' shadow maps this frame: how many slots, each one's light (index in the light file's lights;
  // UINT32_MAX: a free slot) and its view space to clip space (rows of a 4x4). The maps are kept from frame to frame:
  // lampShadowDue has a bit for each slot to draw this frame, lampShadowReady for each the stage may read.
  uint32_t lampShadowCount = 0;
  uint32_t lampShadowDue = 0;
  uint32_t lampShadowReady = 0;
  std::array<uint32_t, 4> lampShadowLight{};
  std::array<std::array<float, 16>, 4> lampShadow{};
  // Reimagined sky: the file's moon texture ("moontex KEY"), found at the capture (texture packs can replace it).
  TextureHandle moonTexture;
  // Frame interpolation: in-between image i's view (view's draws, interpolated as that image draws them), when bit i
  // of imageViews is set. Set at the seal; image_camera makes that image's camera from it.
  static constexpr uint32_t kMaxImageViews = 3;
  std::array<std::array<float, 12>, kMaxImageViews> imageView{};
  uint32_t imageViews = 0;
};
void note_camera(const Mat4x4<float>& projection, const webgpu::Viewport& viewport) noexcept;
// A solid perspective draw's position matrix (12 floats, rows of a 3x4): a vote for the view matrix.
void note_world_matrix(const float* matrix, float projX, float projY) noexcept;
const Camera& camera() noexcept;
// In-between image `image`'s camera: the image's own view (its draws were drawn with the interpolated camera), and the
// shadow maps' matrices taking that view's space to the maps' (the maps hold the frame's world: they are drawn from
// the frame's own matrices). The camera itself for the frame's own image (image < 0) or an image with no view.
Camera image_camera(const Camera& camera, int32_t image) noexcept;

// Relighting experiment (NO100F_RELIGHT=<light file>): solid perspective draws lose their baked vertex colours
// (shader.cpp) and the stage lights the solid scene from the file's ambient, moon and point lights (world space).
bool relighting() noexcept;
// -1 = no light file, 0 = off, 1 = on. set_relight: 0 off, 1 on, 2 reload the light file (dev menu "relight").
int relight_state() noexcept;
void set_relight(int mode) noexcept;
// Reimagined quality: 0 low, 1 medium, 2 high (the light files' "quality" lines say what each level leaves out). The
// scene is read again at the new level, at once.
void set_relight_quality(int quality) noexcept;
int relight_quality() noexcept;
// The light file to use from now on (read at once; empty = none): the runtime gives each level's.
void set_relight_file(const std::string& path) noexcept;
// Changes with every set_relight: the pipeline state memo is redone (the relight bit is in the pipeline config).
unsigned relight_generation() noexcept;
// The light file's unlit textures ("unlit KEY", KEY as TextureRef::debugKey): drawn as the game draws them.
bool is_unlit_texture(const std::string& key) noexcept;
// The file's emissive textures ("emissive KEY STRENGTH"): STRENGTH as 0-255 (0: not emissive), for
// ShaderConfig.emissive. A relit draw sampling one is drawn again after the relighting, adding its colour.
uint8_t emissive_strength(const std::string& key) noexcept;
// Its HALO ("emissive KEY STRENGTH HALO") the same way: that share of its colour is drawn into the bloom's light
// target too, so the bloom glows round it (0: no halo).
uint8_t emissive_halo(const std::string& key) noexcept;
// Its colour ("emissive KEY STRENGTH HALO R G B"), 0-255 each; all 0: its own colour.
std::array<uint8_t, 3> emissive_tint(const std::string& key) noexcept;
// "warmglow KEY": its glow and halo only from its warm texels (ShaderConfig.emissiveWarm), so a lit window's frame
// stays unlit.
bool is_warm_glow_texture(const std::string& key) noexcept;
// The light file's hidden textures ("hide KEY"): draws that sample one are skipped (painted shadow decals).
bool is_hidden_texture(const std::string& key) noexcept;
// The file's opaque textures ("opaque KEY"): drawn without blending, so the game can't fade them.
bool is_opaque_texture(const std::string& key) noexcept;
// The file's glass textures ("glass KEY"): their pale texels are clear glass (ShaderConfig.glass), drawn as a cut-out's
// fringe (blended, no depth write, after the solid scene); the rest solid.
bool is_glass_texture(const std::string& key) noexcept;
// The file's grass textures ("fuzz KEY HEIGHT [LAYERS] [green]"): true with its HEIGHT (units), LAYERS and whether
// blades grow only on its green texels; a solid relit draw sampling one is drawn again as LAYERS shells
// (ShaderConfig.fuzz, instanced), so its surfaces grow short grass.
bool fuzz_texture(const std::string& key, float& height, int& layers, bool& green) noexcept;
// Reimagined "spin KEY": a model with this texture is turned by spin_angle (from where it stands in the world, given its
// position matrix: rows of a 3x4) about its own up axis; false (no turn) when it isn't upright in the level.
bool is_spin_texture(const std::string& key) noexcept;
bool spin_angle(const float* positionMatrix, float projX, float projY, float& angle) noexcept;
// Dev tool (the dev menu's "lampfind"): the vertices of every draw with this texture, gathered into posts standing in the
// world, so a level's old lamp posts give the new lamps' places. set_find_texture("") stops; another key starts again.
// finding_texture says whether one is set (cheap); is_find_texture whether `key` is it; note_found_positions takes a
// draw's positions in view space (x y z each); found_posts_report is one "lamp" line per post gathered so far.
void set_find_texture(const std::string& key) noexcept;
bool finding_texture() noexcept;
bool is_find_texture(const std::string& key) noexcept;
void note_found_positions(const float* viewPositions, size_t count) noexcept;
std::string found_posts_report() noexcept;
// The file's "deblue" (0-255) for the relit draws' shader (ShaderConfig.deblue).
uint8_t relight_deblue() noexcept;

// Moon shadows: the solid scene is drawn a second time from the moon into a depth map, before the stage. Each solid
// draw gets a copy of its uniforms (shader_info.cpp build_uniform), whose projection is replaced, once the frame's
// camera is known (common.cpp, at the stage), by the camera's view space to the shadow map's clip space.
// note_shadow_uniform: the absolute offset of a copy's projection in the uniform staging buffer.
void note_shadow_uniform(size_t offset) noexcept;
// Writes Camera::shadow (or a matrix that draws nothing) into every copy noted this frame; `uniforms` = the staging.
void write_shadow_uniforms(uint8_t* uniforms) noexcept;
// The frame is submitted in parts: the copies' staging is gone.
void drop_shadow_uniforms() noexcept;
// The shadow map's targets for EFB pipelines with `samples` per pixel: a colour target and stand-ins for the motion
// targets (`motion`) that the pipelines write too, and the depth map itself. Square, `size` texels.
struct ShadowTargets {
  wgpu::TextureView color, depth, motion, motionDepth, mark;
  uint32_t size = 0;
};
const ShadowTargets& shadow_targets(uint32_t samples, bool motion);
// Reimagined props (lamp posts, the campfire's logs and rocks) into a shadow map `depth`, in a pass of their own after
// the game's draws there: the moon's (`lampSlot` -1) or lamp map `lampSlot` (without that lamp's own post).
void encode_props_shadow(const wgpu::CommandEncoder& encoder, const wgpu::TextureView& depth, const Camera& camera,
                         uint32_t samples, int lampSlot = -1);
// Reimagined lamp shadows: up to kMaxLampShadows maps, each drawn like the moon's from the solid draws' own uniform
// copies (lamp_shadow_slots per draw, noted with note_lamp_shadow_uniform; matrices written with the moon's).
constexpr uint32_t kMaxLampShadows = 4;
constexpr float kLampShadowNear = 0.3f;     // its map starts this far below the light
constexpr float kLampShadowTanHalf = 2.75f;  // about 70 degrees each way from straight down
struct LampShadowTargets {
  std::array<wgpu::TextureView, kMaxLampShadows> depth;
  wgpu::TextureView color, motion, motionDepth, mark;
  uint32_t size = 0;
};
const LampShadowTargets& lamp_shadow_targets(uint32_t samples, bool motion);
uint32_t lamp_shadow_slots() noexcept;
// Whether lamp map `slot` is drawn this frame (the maps are kept and redrawn in turns): only those need the copies.
bool lamp_shadow_due(uint32_t slot) noexcept;
void note_lamp_shadow_uniform(uint32_t slot, size_t offset) noexcept;

// The light file's night sky ("sky", "moondisc", "stars"): drawn over the whole EFB at the start of the scene's pass
// (right after its clear, before the game draws anything), from the stage camera; the game's draws cover it.
// `motion`: the pass has the motion targets (left alone).
bool sky_wanted(const Camera& camera) noexcept;
// Reimagined lamps: whether the light file has any, and their glowing globes drawn into `pass` (one colour target in the
// EFB's format, the scene's depth): at the stage after the relighting, and into the bloom's light target.
bool lamps_wanted(const Camera& camera) noexcept;
void encode_lamp_glow(const wgpu::RenderPassEncoder& pass, const Camera& camera, wgpu::Extent3D size,
                      uint32_t samples);
void encode_sky(const wgpu::RenderPassEncoder& pass, const Camera& camera, wgpu::Extent3D size, uint32_t samples,
                bool motion);

// Reimagined smooth normals: the target the relit draws with vertex normals write their normals into before the
// stage (view space, alpha 1 where there is one; the EFB's size and samples), made or remade as needed.
wgpu::TextureView normal_target(wgpu::Extent3D size, uint32_t samples);

// The stage itself, encoded between the two EFB passes: draws over `color` (the EFB, `samples` per pixel, `size`),
// reading `depth` (its depth buffer).
void encode(const wgpu::CommandEncoder& encoder, const wgpu::TextureView& color, const wgpu::TextureView& depth,
            wgpu::Extent3D size, uint32_t samples, const Camera& camera);

// Frees the occlusion targets when nothing uses them any more (run where encode runs: it uses them there). Commands
// already recorded keep their own references.
void release_unused_targets() noexcept;
bool holds_targets() noexcept;

// Releases the stage's GPU objects (before the device goes).
void shutdown() noexcept;
} // namespace aurora::gfx::scene_stage
