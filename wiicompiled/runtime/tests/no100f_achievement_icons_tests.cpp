#include "no100f_achievement_icons.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace GameLayout {
bool DecodeGxImage(const uint8_t*, size_t, uint32_t, uint32_t, uint32_t, std::vector<uint8_t>&,
                   const uint8_t*, size_t, uint32_t) {
    return false;
}
}

static void Require(bool condition) {
    if (!condition) throw std::runtime_error("achievement icon test failed");
}

int main(int argc, char** argv) {
    Require(argc == 2);
    const auto root = std::filesystem::path(argv[1]) /
        ("achievement-icon-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::error_code ec;
    Require(std::filesystem::create_directory(root));
    Require(std::filesystem::create_directory(root / "files"));
    const auto cache = root / "cache";
    std::string error;
    Require(!no100f_achievement_icons::Generate(root, cache, error));
    Require(error.find("boot.HIP") != std::string::npos);
    {
        std::ofstream out(root / "files" / "boot.HIP", std::ios::binary);
        out.write("HIPA\0\0\0\0DICT\xff\xff\xff\xff", 16);
    }
    Require(!no100f_achievement_icons::Generate(root, cache, error));
    Require(error.find("boot.HIP") != std::string::npos);

    const auto icon = cache / "test.rgba";
    auto write = [&](const std::vector<uint8_t>& bytes) {
        std::ofstream out(icon, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
    };
    no100f_achievement_icons::Image image;
    write({'F', 'W', 'A', 'I', 0, 1, 0, 1, 1, 2, 3, 4});
    Require(no100f_achievement_icons::ReadCached(icon, image));
    Require(image.width == 1 && image.height == 1 && image.rgba == std::vector<uint8_t>({1, 2, 3, 4}));
    write({'F', 'W', 'A', 'I', 0, 1, 0, 1, 1, 2, 3});
    Require(!no100f_achievement_icons::ReadCached(icon, image));
    write({'F', 'W', 'A', 'I', 4, 1, 0, 1, 0, 0, 0, 0});
    Require(!no100f_achievement_icons::ReadCached(icon, image));
    write({'B', 'A', 'D', '!', 0, 1, 0, 1, 1, 2, 3, 4});
    Require(!no100f_achievement_icons::ReadCached(icon, image));
    std::filesystem::remove_all(root, ec);
    Require(!ec);
}
