#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace no100f_achievement_icons {

struct Image {
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> rgba;
};

// Reads only the player's extracted game files. Returns a diagnostic on failure.
bool Generate(const std::filesystem::path& disc, const std::filesystem::path& cache, std::string& error);
std::filesystem::path CacheDirectory();
bool ReadCached(const std::filesystem::path& path, Image& image);

} // namespace no100f_achievement_icons

namespace GameLayout {
bool DecodeGxImage(const uint8_t* src, size_t size, uint32_t format, uint32_t width, uint32_t height,
                   std::vector<uint8_t>& rgba, const uint8_t* palette, size_t paletteSize, uint32_t paletteFormat);
}
