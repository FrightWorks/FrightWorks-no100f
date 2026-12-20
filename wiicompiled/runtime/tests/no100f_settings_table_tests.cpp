// The settings table (settings_table.h), which F10 draws its rows from, against the two other places that list the
// same settings: RecompLauncher's settings screen (recomplauncher.json at the repo root) and the config reader
// (runtime_config.h). A value one of them offers and another doesn't take fails here, not on a player's screen.
#include "runtime_config.h"
#include "settings_table.h"
#include "test_json.h"

#include <cmath>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>

namespace {

using SettingsTable::Setting;
using TestJson::Member;
using TestJson::Reader;
using TestJson::Require;
using TestJson::Value;

// RecompLauncher's settings that aren't in the table: F10 draws them as its own sliders and switches.
const std::set<std::string> kSliders = {"volume", "music_volume", "sound_effects_volume", "voices_volume", "ui_volume"};
const std::set<std::string> kOwnRows = {"hdr", "layout", "rumble", "muted", "show_fps"};

std::string Name(const Setting& setting) { return std::string("setting ") + setting.id; }

void TableTests() {
    std::set<std::string> ids;
    std::set<std::string> keys;
    for (const Setting& setting : SettingsTable::kSettings) {
        Require(ids.insert(setting.id).second, Name(setting) + " is in the table twice");
        Require(keys.insert(std::string(setting.section) + "/" + setting.key).second, Name(setting) + ": its key is in the table twice");
        Require(setting.label[0] != '\0' && setting.help[0] != '\0', Name(setting) + " needs a label and details");
        Require(setting.count >= 2, Name(setting) + " needs at least two values");
        Require(SettingsTable::IndexOf(setting, setting.fallback) >= 0, Name(setting) + ": its fallback is none of its values");
        std::set<std::string> labels;
        std::set<std::string> raws;
        for (size_t i = 0; i < setting.count; ++i) {
            Require(labels.insert(setting.choices[i].label).second, Name(setting) + " has a label twice");
            Require(raws.insert(setting.choices[i].raw).second, Name(setting) + " has a value twice");
        }
        Require(SettingsTable::Find(setting.id) == &setting, Name(setting) + " isn't found by its id");
    }
    Require(SettingsTable::Find("no_such_setting") == nullptr, "Find makes up a setting");
}

// ---- The config reader takes every value --------------------------------------------------------------------------

// Whether the reader kept `raw` for this setting. Every setting of the table has its line here.
bool ReaderTook(const Setting& setting, const RuntimeUserConfig& config, const std::string& raw) {
    const auto flag = [&](const std::optional<bool>& value) { return value && (*value ? "true" : "false") == raw; };
    const auto text = [&](const std::optional<std::string>& value) { return value && '"' + *value + '"' == raw; };
    const auto number = [&](const auto& value) {
        return value && std::fabs(static_cast<double>(*value) - std::stod(raw)) < 1e-6;
    };
    const std::string_view id = setting.id;
    if (id == "display_mode") return text(config.displayMode);
    if (id == "resolution") return number(config.resolutionMultiplier);
    if (id == "aspect") return number(config.aspectMode);
    if (id == "fps60") return flag(config.fps60);
    if (id == "vsync") return flag(config.vsync);
    if (id == "skip_intro") return flag(config.skipIntro);
    if (id == "hd_textures") return flag(config.textureReplacements);
    if (id == "msaa") return number(config.msaa);
    if (id == "sharp_font") return flag(config.sharpFont);
    if (id == "sharp_icons") return flag(config.sharpIcons);
    if (id == "graphics_api") return text(config.graphicsApi);
    if (id == "frame_interpolation") return number(config.frameInterpolationFps);
    if (id == "motion_blur") return number(config.motionBlur);
    if (id == "ink_outlines") return number(config.inkOutlines);
    if (id == "ambient_occlusion") return number(config.ambientOcclusion);
    if (id == "bloom") return number(config.bloom);
    if (id == "holiday") return text(config.holiday);
    if (id == "discord") return flag(config.discordPresenceEnabled);
    if (id == "dev_tools") return flag(config.devTools);
    if (id == "reimagined") return flag(config.reimagined);
    if (id == "reimagined_quality") return text(config.reimaginedQuality);
    Require(false, Name(setting) + " has no line in settings_table_tests' ReaderTook");
    return false;
}

void ReaderTests() {
    for (const Setting& setting : SettingsTable::kSettings) {
        for (size_t i = 0; i < setting.count; ++i) {
            const std::string raw = setting.choices[i].raw;
            // The table has Windows' graphics APIs; the reader takes the ones this system has.
            if (std::string_view(setting.id) == "graphics_api" &&
                !RuntimeConfigFile::IsSupportedGraphicsApi(raw.substr(1, raw.size() - 2))) {
                continue;
            }
            std::istringstream input(std::string("[") + setting.section + "]\n" + setting.key + " = " + raw + "\n");
            const RuntimeUserConfig config = RuntimeConfigFile::ParseConfig(input, "settings_table_tests.toml");
            Require(ReaderTook(setting, config, raw),
                    Name(setting) + ": the config reader doesn't take " + setting.key + " = " + raw);
        }
    }
}

// ---- The levels' names and strengths are the reader's own lists ---------------------------------------------------

template <size_t N>
void LevelTests(const char* id, const RuntimeConfigFile::MotionBlurLevel (&levels)[N]) {
    const Setting* setting = SettingsTable::Find(id);
    Require(setting != nullptr && setting->count == N, std::string(id) + ": the table and runtime_config.h differ in length");
    for (size_t i = 0; i < N; ++i) {
        Require(std::string(setting->choices[i].label) == levels[i].name &&
                    std::string(setting->choices[i].raw) == std::to_string(levels[i].percent),
                std::string(id) + ": level " + levels[i].name + " differs between the table and runtime_config.h");
    }
}

void LevelTests() {
    LevelTests("motion_blur", RuntimeConfigFile::kMotionBlurLevels);
    LevelTests("ambient_occlusion", RuntimeConfigFile::kAmbientOcclusionLevels);
    LevelTests("bloom", RuntimeConfigFile::kBloomLevels);
    const Setting* ink = SettingsTable::Find("ink_outlines");
    Require(ink != nullptr && ink->count == std::size(RuntimeConfigFile::kInkOutlineLevels), "ink_outlines: lengths differ");
    for (size_t i = 0; i < ink->count; ++i) {
        Require(std::string(ink->choices[i].label) == RuntimeConfigFile::kInkOutlineLevels[i] &&
                    std::string(ink->choices[i].raw) == std::to_string(i),
                "ink_outlines: a level differs between the table and runtime_config.h");
    }
}

// ---- RecompLauncher's settings screen ------------------------------------------------------------------------------

// The one "section/key": value of a choice's "set" or a setting's "defaults".
std::pair<std::string, std::string> OnlyMember(const Value& object, const std::string& what) {
    Require(object.kind == Value::Kind::Object && object.members.size() == 1, what + " should set exactly one key");
    Require(object.members[0].second.kind == Value::Kind::String, what + ": the value should be text");
    return {object.members[0].first, object.members[0].second.text};
}

void ManifestTests(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    Require(file.good(), "can't open " + path);
    std::stringstream buffer;
    buffer << file.rdbuf();
    const Value manifest = Reader(buffer.str()).Document();

    std::set<std::string> seen;
    for (const Value& item : Member(manifest, "settings", Value::Kind::Array).items) {
        const std::string id = Member(item, "id", Value::Kind::String).text;
        const std::string what = "recomplauncher.json's " + id;
        Require(seen.insert(id).second, what + " is there twice");
        if (item.Find("slider") != nullptr) {
            Require(kSliders.count(id) == 1, what + " is a slider the test doesn't know: add it to kSliders");
            continue;
        }
        const Setting* setting = SettingsTable::Find(id);
        if (setting == nullptr) {
            Require(kOwnRows.count(id) == 1,
                    what + " isn't in settings_table.h: add it there (or to kOwnRows, if F10 draws it itself)");
            continue;
        }
        const std::string key = std::string(setting->section) + "/" + setting->key;
        Require(Member(item, "label", Value::Kind::String).text == setting->label,
                what + ": its label isn't the table's (" + setting->label + ")");
        const auto& choices = Member(item, "choices", Value::Kind::Array).items;
        Require(choices.size() == setting->count, what + ": the table has " + std::to_string(setting->count) + " values");
        for (size_t i = 0; i < choices.size(); ++i) {
            const std::string label = Member(choices[i], "label", Value::Kind::String).text;
            const auto set = OnlyMember(Member(choices[i], "set", Value::Kind::Object), what + ", " + label);
            Require(label == setting->choices[i].label,
                    what + ": value " + std::to_string(i + 1) + " is \"" + label + "\", the table's is \"" +
                        setting->choices[i].label + "\"");
            Require(set.first == key && set.second == setting->choices[i].raw,
                    what + ", " + label + ": sets " + set.first + " = " + set.second + ", the table has " + key + " = " +
                        setting->choices[i].raw);
        }
        const auto defaults = OnlyMember(Member(item, "defaults", Value::Kind::Object), what + "'s defaults");
        Require(defaults.first == key && defaults.second == setting->fallback,
                what + ": its default isn't the game's (" + setting->fallback + ")");
    }
    for (const Setting& setting : SettingsTable::kSettings) {
        Require(seen.count(setting.id) == 1, Name(setting) + " isn't in recomplauncher.json: RecompLauncher's players can't set it");
    }
    for (const std::string& id : kSliders) Require(seen.count(id) == 1, "kSliders names " + id + ", which recomplauncher.json doesn't have");
    for (const std::string& id : kOwnRows) Require(seen.count(id) == 1, "kOwnRows names " + id + ", which recomplauncher.json doesn't have");
}

} // namespace

int main(int argc, char** argv) {
    try {
        Require(argc == 2, "usage: no100f_settings_table_tests <recomplauncher.json>");
        TableTests();
        ReaderTests();
        LevelTests();
        ManifestTests(argv[1]);
    } catch (const std::exception& e) {
        std::cerr << "FAILED: " << e.what() << '\n';
        return 1;
    }
    std::cout << "no100f_settings_table_tests: ok\n";
    return 0;
}
