#pragma once

// Reading the game's HIP archives from the player's extracted disc (achievement icons, the unlock sound).

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

namespace no100f_hip {

using Bytes = std::vector<uint8_t>;

inline uint16_t Be16(const uint8_t* p) { return uint16_t(uint16_t(p[0]) << 8 | p[1]); }
inline uint32_t Be32(const uint8_t* p) {
    return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}

inline bool ReadFile(const std::filesystem::path& path, Bytes& data, size_t maxSize = 256 * 1024 * 1024) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return false;
    const auto size = in.tellg();
    if (size <= 0 || static_cast<uint64_t>(size) > maxSize) return false;
    data.resize(static_cast<size_t>(size));
    in.seekg(0);
    return bool(in.read(reinterpret_cast<char*>(data.data()), size));
}

struct Asset { uint32_t id; std::string type, name; size_t offset, size; };

// The asset table of a HIP file (HIPA, then DICT/ATOC blocks holding AHDR entries). False if it's malformed.
inline bool Assets(const Bytes& data, std::vector<Asset>& assets) {
    if (data.size() < 8 || std::memcmp(data.data(), "HIPA", 4) != 0) return false;
    const auto walk = [&](auto&& self, size_t begin, size_t end, unsigned depth) -> bool {
        if (depth > 4 || end > data.size()) return false;
        size_t at = begin;
        while (at < end) {
            if (end - at < 8) return false;
            const uint8_t* p = data.data() + at;
            const size_t size = Be32(p + 4), body = at + 8;
            if (size > end - body) return false;
            const std::string_view tag(reinterpret_cast<const char*>(p), 4);
            if (tag == "DICT" || tag == "ATOC") {
                if (!self(self, body, body + size, depth + 1)) return false;
            } else if (tag == "AHDR") {
                if (size < 24) return false;
                const uint8_t* h = data.data() + body;
                const size_t offset = Be32(h + 8), length = Be32(h + 12);
                if (offset > data.size() || length > data.size() - offset) return false;
                std::string name;
                if (size >= 36 && std::memcmp(h + 24, "ADBG", 4) == 0) {
                    const size_t n = std::min<size_t>(Be32(h + 28), size - 32);
                    if (n >= 4) {
                        const char* text = reinterpret_cast<const char*>(h + 36);
                        const size_t max = n - 4;
                        size_t len = 0;
                        while (len < max && text[len]) ++len;
                        name.assign(text, len);
                    }
                }
                assets.push_back({Be32(h), std::string(reinterpret_cast<const char*>(h + 4), 4), name, offset, length});
            }
            at = body + size;
        }
        return at == end;
    };
    return walk(walk, 8, data.size(), 0) && !assets.empty();
}

} // namespace no100f_hip
