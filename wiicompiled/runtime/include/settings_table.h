#pragma once

#include <cstddef>
#include <string_view>

// The game's settings that have a fixed list of values, written once. F10 (settings_overlay.cpp) takes its rows'
// names, values and details from here, and settings_table_tests checks two other things against it: RecompLauncher's
// settings screen (recomplauncher.json at the repo root) and what the config reader accepts (runtime_config.h). A new
// setting, or a new value of one, goes here first.
//
// Not here yet: sliders (the volumes), and the settings F10 draws as its own switches (vibration, the controller
// layout, mute, HDR, Show FPS). The test names them, so a setting RecompLauncher lists is either here or there.
namespace SettingsTable {

enum class Apply {
    Live,       // changes while the game runs
    NextStart,  // read once, when the game starts: F10 saves it, marks the row and offers a restart (a new one also
                // gets its line in settings_overlay.cpp's StartedRaw)
};

struct Choice {
    const char* label;
    const char* raw;  // the value as Config.toml has it (text keeps its quotes): recomplauncher.json's "set" value
};

struct Setting {
    const char* id;       // recomplauncher.json's id
    const char* section;  // [section] in Config.toml
    const char* key;
    const char* label;
    const char* help;  // F10's details panel
    const Choice* choices;
    size_t count;
    const char* fallback;  // the raw value the game goes by when the key is missing
    Apply apply;
};

namespace detail {

// In the order of AuroraDisplayMode, which F10's row uses as its index.
inline constexpr Choice kDisplayMode[] = {
    {"Window", "\"windowed\""}, {"Borderless fullscreen", "\"borderless\""}, {"Exclusive fullscreen", "\"exclusive\""},
};
// Render heights: 1x is 480 lines in every picture shape, the width follows the shape.
inline constexpr Choice kResolution[] = {
    {"Auto (screen size)", "0"}, {"0.5x (240p)", "0.5"}, {"0.75x (360p)", "0.75"}, {"1x (480p)", "1"},
    {"1.5x (720p)", "1.5"}, {"2x (960p)", "2"}, {"2.25x (1080p)", "2.25"}, {"3x (1440p)", "3"},
    {"4x (1920p)", "4"}, {"4.5x (4K)", "4.5"}, {"6x (2880p)", "6"}, {"8x (3840p)", "8"},
};
// The raw values are DisplaySettings' kAspect numbers.
inline constexpr Choice kAspect[] = {
    {"Original 4:3", "0"}, {"16:9", "1"}, {"Fill Window", "2"}, {"Cinematic 2.39:1", "3"},
};
inline constexpr Choice kFrameRate[] = {{"30 fps (original)", "false"}, {"60 fps", "true"}};
inline constexpr Choice kOffOn[] = {{"Off", "false"}, {"On", "true"}};
inline constexpr Choice kOnOff[] = {{"On", "true"}, {"Off", "false"}};
inline constexpr Choice kIntro[] = {{"Play them", "false"}, {"Skip them", "true"}};
inline constexpr Choice kHdTextures[] = {{"On", "true"}, {"Off (original textures)", "false"}};
inline constexpr Choice kMsaa[] = {{"Off", "1"}, {"2x MSAA", "2"}, {"4x MSAA", "4"}, {"8x MSAA", "8"}};
// Windows' list; RuntimeConfigFile::IsSupportedGraphicsApi says which of them this system takes.
inline constexpr Choice kGraphicsApi[] = {
    {"Automatic", "\"auto\""}, {"Direct3D 12", "\"d3d12\""}, {"Vulkan", "\"vulkan\""},
};
inline constexpr Choice kFrameInterpolation[] = {{"Off", "0"}, {"120 FPS", "120"}, {"180 FPS", "180"}};
// The same levels as RuntimeConfigFile::kMotionBlurLevels, kInkOutlineLevels, kAmbientOcclusionLevels, kBloomLevels.
inline constexpr Choice kMotionBlur[] = {
    {"Off", "0"}, {"Extra low", "10"}, {"Low", "20"}, {"Medium", "30"}, {"High", "40"}, {"Extra high", "50"},
};
inline constexpr Choice kInkOutlines[] = {{"Off", "0"}, {"Thin", "1"}, {"Bold", "2"}};
inline constexpr Choice kAmbientOcclusion[] = {{"Off", "0"}, {"Low", "35"}, {"Medium", "65"}};
inline constexpr Choice kBloom[] = {{"Off", "0"}, {"Low", "40"}, {"Medium", "70"}, {"High", "100"}};
// In the order of aurora_set_reimagined_quality's levels, which F10's row uses as its index.
inline constexpr Choice kReimaginedQuality[] = {{"Low", "\"low\""}, {"Medium", "\"medium\""}, {"High", "\"high\""}};
// The dates of no100f_holidays.cpp's events; another date ("MM-DD"), set by hand, shows as it is written.
inline constexpr Choice kHoliday[] = {
    {"By today's date", "\"auto\""}, {"Off", "\"off\""}, {"New Year's Day", "\"01-01\""},
    {"St. Patrick's Day", "\"03-17\""}, {"Fourth of July", "\"07-04\""}, {"Halloween", "\"10-31\""},
    {"Christmas", "\"12-25\""}, {"Confetti fireworks", "\"confetti\""},
};

template <size_t N>
constexpr Setting Make(const char* id, const char* section, const char* key, const char* label, const char* help,
                       const Choice (&choices)[N], const char* fallback, Apply apply) {
    return Setting{id, section, key, label, help, choices, N, fallback, apply};
}

} // namespace detail

inline constexpr Setting kSettings[] = {
    detail::Make("display_mode", "video", "display_mode", "Display mode",
                 "A window, borderless fullscreen (F11 switches), or exclusive fullscreen, which asks the display for the "
                 "closest mode at the game's frame rate (60 Hz, or the frame interpolation target).",
                 detail::kDisplayMode, "\"borderless\"", Apply::Live),
    detail::Make("resolution", "video", "resolution_multiplier", "Resolution",
                 "How sharply the game is drawn: higher is sharper and harder on the graphics card. Auto matches the "
                 "window or screen.",
                 detail::kResolution, "2.25", Apply::Live),
    detail::Make("aspect", "video", "aspect_mode", "Picture shape",
                 "Original 4:3 is the picture the game was made for. 16:9 is widescreen, Fill Window stretches to the "
                 "window, and Cinematic is a 2.39:1 letterbox.",
                 detail::kAspect, "2", Apply::Live),
    detail::Make("fps60", "video", "fps60", "Frame rate",
                 "30 fps is the game's original speed; 60 fps is smoother, and the game keeps its speed. Frame "
                 "interpolation (Graphics) needs 60 fps.",
                 detail::kFrameRate, "false", Apply::NextStart),
    detail::Make("vsync", "video", "vsync", "V-Sync",
                 "Each frame waits for the display: stops tearing, and can add a little input delay.",
                 detail::kOffOn, "false", Apply::Live),
    detail::Make("skip_intro", "video", "skip_intro", "Intro movies",
                 "Whether the logo and intro movies play when the game starts.",
                 detail::kIntro, "false", Apply::Live),
    detail::Make("hd_textures", "video", "texture_replacements", "HD textures",
                 "Sharper textures from your texture packs. Off shows the game's original textures.",
                 detail::kHdTextures, "true", Apply::NextStart),
    detail::Make("msaa", "video", "msaa", "Anti-aliasing", "Smooths jagged edges. Higher is smoother and harder on the "
                 "graphics card.",
                 detail::kMsaa, "1", Apply::NextStart),
    detail::Make("sharp_font", "video", "sharp_font", "Sharp lettering",
                 "Redraws the menu and caption lettering at a high resolution.",
                 detail::kOnOff, "true", Apply::NextStart),
    detail::Make("sharp_icons", "video", "sharp_icons", "Sharp icons",
                 "Redraws the pause menu and map icons at a high resolution where no texture pack has them.",
                 detail::kOnOff, "true", Apply::NextStart),
    detail::Make("graphics_api", "video", "graphics_api", "Graphics API",
                 "What the game draws with. Leave it on Automatic unless the game won't start or draws wrongly.",
                 detail::kGraphicsApi, "\"auto\"", Apply::NextStart),
    detail::Make("frame_interpolation", "video", "frame_interpolation_fps", "Frame interpolation",
                 "Draws extra frames between the game's own for smoother motion.",
                 detail::kFrameInterpolation, "0", Apply::Live),
    detail::Make("motion_blur", "video", "motion_blur", "Motion blur", "Blurs fast motion a little, like a film camera.",
                 detail::kMotionBlur, "0", Apply::Live),
    detail::Make("ink_outlines", "video", "ink_outlines", "Ink outlines",
                 "Cartoon lines around characters and objects. Bold also draws sharp edges inside them.",
                 detail::kInkOutlines, "0", Apply::Live),
    detail::Make("ambient_occlusion", "video", "ambient_occlusion", "Ambient occlusion",
                 "Soft shade where surfaces meet: in corners, creases and under things.",
                 detail::kAmbientOcclusion, "0", Apply::Live),
    detail::Make("bloom", "video", "bloom", "Bloom", "A soft glow around lit windows, lamp light, fire and sparkles.",
                 detail::kBloom, "0", Apply::Live),
    detail::Make("holiday", "game", "holiday", "Holiday events",
                 "Fireworks and decorations outside Mystic Manor and in the playground, on their real dates, or on the "
                 "day you pick here.",
                 detail::kHoliday, "\"auto\"", Apply::NextStart),
    detail::Make("reimagined", "game", "reimagined", "Reimagined (experimental)",
                 "A new look for the levels that have one: a moonlit night sky, new lamps, real shadows and a campfire. "
                 "Only the playground so far; the other levels look as they always did.",
                 detail::kOffOn, "false", Apply::Live),
    detail::Make("reimagined_quality", "game", "reimagined_quality", "Reimagined quality",
                 "How much of the new look is drawn. Lower levels are for slower graphics cards: Medium has lighter "
                 "trees, thinner long grass and fewer lamp shadows; Low also has no long grass, no lamp shadows and "
                 "fewer trees.",
                 detail::kReimaginedQuality, "\"high\"", Apply::Live),
    detail::Make("discord", "discord", "enabled", "Discord status",
                 "With the Discord app running, your status shows the level you're on, your completion and Snacks, with "
                 "buttons for friends to get the game. Discord's Activity Privacy settings decide who sees it.",
                 detail::kOnOff, "true", Apply::NextStart),
    detail::Make("dev_tools", "game", "dev_tools", "Developer tools",
                 "The F8 dev menu, F3 video recording and a DEV mark on the screen. Achievements are off while it is on, "
                 "and a save made with it on can't unlock them.",
                 detail::kOffOn, "false", Apply::NextStart),
};

constexpr const Setting* Find(std::string_view id) {
    for (const Setting& setting : kSettings) {
        if (id == setting.id) return &setting;
    }
    return nullptr;
}

// The place of `raw` among the setting's choices, or -1 (a value set by hand that is none of them). Numbers compare
// by value in the callers that need it (a file may say 2.250): this is the exact text.
constexpr int IndexOf(const Setting& setting, std::string_view raw) {
    for (size_t i = 0; i < setting.count; ++i) {
        if (raw == setting.choices[i].raw) return static_cast<int>(i);
    }
    return -1;
}

} // namespace SettingsTable
