#include "no100f_achievement_icons.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <map>
#include <optional>
#include <string_view>
#include <system_error>

#ifdef _WIN32
#include <windows.h>
#include <process.h>
#else
#include <unistd.h>
#endif

namespace no100f_achievement_icons {
namespace {

using Bytes = std::vector<uint8_t>;

uint16_t Be16(const uint8_t* p) { return uint16_t(uint16_t(p[0]) << 8 | p[1]); }
uint16_t Le16(const uint8_t* p) { return uint16_t(uint16_t(p[1]) << 8 | p[0]); }
uint32_t Be32(const uint8_t* p) {
    return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}
uint32_t Le32(const uint8_t* p) {
    return uint32_t(p[3]) << 24 | uint32_t(p[2]) << 16 | uint32_t(p[1]) << 8 | p[0];
}
float LeFloat(const uint8_t* p) {
    const uint32_t bits = Le32(p);
    float result;
    std::memcpy(&result, &bits, sizeof(result));
    return result;
}

bool ReadFile(const std::filesystem::path& path, Bytes& data, size_t maxSize = 256 * 1024 * 1024) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return false;
    const auto size = in.tellg();
    if (size <= 0 || static_cast<uint64_t>(size) > maxSize) return false;
    data.resize(static_cast<size_t>(size));
    in.seekg(0);
    return bool(in.read(reinterpret_cast<char*>(data.data()), size));
}

struct Asset { uint32_t id; std::string type, name; size_t offset, size; };

bool HipAssets(const Bytes& data, std::vector<Asset>& assets) {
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

struct Chunk { uint32_t type; size_t body, size; };

bool Chunks(const Bytes& data, size_t begin, size_t end, std::vector<Chunk>& out) {
    if (begin > end || end > data.size()) return false;
    for (size_t at = begin; at < end;) {
        if (end - at < 12) return false;
        const uint32_t type = Le32(&data[at]);
        const size_t size = Le32(&data[at + 4]), body = at + 12;
        if (size > end - body) return false;
        out.push_back({type, body, size});
        at = body + size;
    }
    return true;
}

std::optional<Chunk> Child(const Bytes& data, const Chunk& parent, uint32_t type) {
    std::vector<Chunk> children;
    if (!Chunks(data, parent.body, parent.body + parent.size, children)) return std::nullopt;
    for (const auto& c : children) if (c.type == type) return c;
    return std::nullopt;
}

std::string LowerStem(std::string s) {
    const auto dot = s.find('.');
    if (dot != std::string::npos) s.resize(dot);
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

bool Texture(const Bytes& data, const Asset& asset, Image& image) {
    std::vector<Chunk> roots;
    if (!Chunks(data, asset.offset, asset.offset + asset.size, roots) || roots.empty() || roots[0].type != 0x16) return false;
    const auto native = Child(data, roots[0], 0x15);
    if (!native) return false;
    const auto chunk = Child(data, *native, 1);
    if (!chunk || chunk->size < 0x6c) return false;
    const uint8_t* h = data.data() + chunk->body;
    if (Be32(h) != 6) return false;
    image.width = Be16(h + 0x5c);
    image.height = Be16(h + 0x5e);
    const uint32_t format = h[0x62], paletteFormat = h[0x63];
    size_t pixelOffset = 0x6c, paletteSize = 0;
    const uint8_t* palette = nullptr;
    if (format == 8 || format == 9) {
        paletteSize = format == 8 ? 32 : 512;
        pixelOffset = 0x68 + paletteSize + 4;
        if (chunk->size < pixelOffset) return false;
        palette = h + 0x68;
    }
    return GameLayout::DecodeGxImage(h + pixelOffset, chunk->size - pixelOffset, format, image.width, image.height,
                                     image.rgba, palette, paletteSize, paletteFormat);
}

struct Vertex { float x, y, z, u, v; };
struct Triangle { uint16_t a, b, c, material; };
struct Model { std::vector<Vertex> vertices; std::vector<Triangle> triangles; std::vector<Image> materials; };

const Asset* FindTexture(const std::vector<Asset>& assets, const std::string& name) {
    for (const auto& a : assets)
        if (a.type == "RWTX" && a.size != 0 && LowerStem(a.name) == name) return &a;
    return nullptr;
}

bool ParseModel(const Bytes& data, const std::vector<Asset>& assets, const Asset& asset,
                const Bytes& boot, const std::vector<Asset>& bootAssets, Model& model) {
    std::vector<Chunk> roots;
    if (!Chunks(data, asset.offset, asset.offset + asset.size, roots) || roots.empty() || roots[0].type != 0x10) return false;
    const auto gl = Child(data, roots[0], 0x1a);
    if (!gl) return false;
    const auto geometry = Child(data, *gl, 0x0f);
    if (!geometry) return false;
    const auto structure = Child(data, *geometry, 1);
    const auto materials = Child(data, *geometry, 8);
    if (!structure || !materials || structure->size < 28) return false;
    const uint8_t* h = data.data() + structure->body;
    const uint32_t flags = Le32(h), triangles = Le32(h + 4), vertices = Le32(h + 8), morphs = Le32(h + 12);
    if ((flags & 0x0c) != 0x0c || !vertices || vertices > 65535 || triangles > 13000 || morphs != 1) return false;
    const size_t colors = size_t(vertices) * 4, uvs = size_t(vertices) * 8, faces = size_t(triangles) * 8;
    const size_t uvOffset = 28 + colors, faceOffset = uvOffset + uvs, morphOffset = faceOffset + faces;
    if (morphOffset + 24 > structure->size || size_t(vertices) * 12 > structure->size - morphOffset - 24 ||
        Le32(h + morphOffset + 16) != 1) return false;
    model.vertices.resize(vertices);
    for (size_t i = 0; i < vertices; ++i) {
        auto& v = model.vertices[i];
        v.u = LeFloat(h + uvOffset + i * 8);
        v.v = LeFloat(h + uvOffset + i * 8 + 4);
        v.x = LeFloat(h + morphOffset + 24 + i * 12);
        v.y = LeFloat(h + morphOffset + 28 + i * 12);
        v.z = LeFloat(h + morphOffset + 32 + i * 12);
        if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z) ||
            !std::isfinite(v.u) || !std::isfinite(v.v) ||
            std::abs(v.x) > 1e8f || std::abs(v.y) > 1e8f || std::abs(v.z) > 1e8f ||
            std::abs(v.u) > 1e6f || std::abs(v.v) > 1e6f) return false;
    }
    std::vector<Chunk> materialChunks;
    if (!Chunks(data, materials->body, materials->body + materials->size, materialChunks)) return false;
    for (const auto& material : materialChunks) {
        if (material.type != 7) continue;
        const auto tex = Child(data, material, 6);
        if (!tex) return false;
        const auto name = Child(data, *tex, 2);
        if (!name || name->size == 0 || name->size > 128) return false;
        const char* text = reinterpret_cast<const char*>(data.data() + name->body);
        size_t length = 0;
        while (length < name->size && text[length]) ++length;
        const std::string stem = LowerStem(std::string(text, length));
        const Asset* texture = FindTexture(assets, stem);
        const Bytes* source = &data;
        if (!texture) { texture = FindTexture(bootAssets, stem); source = &boot; }
        Image image;
        if (!texture || !Texture(*source, *texture, image)) return false;
        model.materials.push_back(std::move(image));
    }
    if (model.materials.empty() || model.materials.size() > 64) return false;
    model.triangles.reserve(triangles);
    for (size_t i = 0; i < triangles; ++i) {
        const uint8_t* t = h + faceOffset + i * 8;
        Triangle tri{Le16(t), Le16(t + 2), Le16(t + 6), Le16(t + 4)};
        if (tri.a >= vertices || tri.b >= vertices || tri.c >= vertices || tri.material >= model.materials.size()) return false;
        model.triangles.push_back(tri);
    }
    return true;
}

Image Render(const Model& model) {
    constexpr int size = 128;
    constexpr float angle = 0.5235987756f;
    struct Point { float x, y, z, u, v; };
    std::vector<Point> points;
    points.reserve(model.vertices.size());
    float minX = std::numeric_limits<float>::max(), maxX = -minX, minY = minX, maxY = -minX;
    for (const auto& v : model.vertices) {
        const float x = v.x * std::cos(angle) - v.z * std::sin(angle);
        const float z = v.x * std::sin(angle) + v.z * std::cos(angle);
        points.push_back({x, v.y, z, v.u, v.v});
        minX = std::min(minX, x); maxX = std::max(maxX, x);
        minY = std::min(minY, v.y); maxY = std::max(maxY, v.y);
    }
    const float extent = std::max(maxX - minX, maxY - minY);
    Image out{size, size, std::vector<uint8_t>(size * size * 4)};
    if (!std::isfinite(extent) || extent <= 0.00001f) return out;
    const float scale = 100.0f / extent;
    for (auto& p : points) {
        p.x = (p.x - (maxX + minX) * 0.5f) * scale + size * 0.5f;
        p.y = -(p.y - (maxY + minY) * 0.5f) * scale + size * 0.5f;
    }
    std::array<float, size * size> depth;
    depth.fill(-std::numeric_limits<float>::infinity());
    for (const auto& t : model.triangles) {
        const auto& a = points[t.a]; const auto& b = points[t.b]; const auto& c = points[t.c];
        const auto& image = model.materials[t.material];
        const float area = (b.y - c.y) * (a.x - c.x) + (c.x - b.x) * (a.y - c.y);
        if (std::abs(area) < 0.00001f) continue;
        const int x0 = std::max(0, int(std::floor(std::min({a.x, b.x, c.x}))));
        const int y0 = std::max(0, int(std::floor(std::min({a.y, b.y, c.y}))));
        const int x1 = std::min(size - 1, int(std::ceil(std::max({a.x, b.x, c.x}))));
        const int y1 = std::min(size - 1, int(std::ceil(std::max({a.y, b.y, c.y}))));
        for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) {
            const float wa = ((b.y - c.y) * (x - c.x) + (c.x - b.x) * (y - c.y)) / area;
            const float wb = ((c.y - a.y) * (x - c.x) + (a.x - c.x) * (y - c.y)) / area;
            const float wc = 1 - wa - wb;
            if (wa < 0 || wb < 0 || wc < 0) continue;
            const float z = wa * a.z + wb * b.z + wc * c.z;
            const size_t dst = size_t(y) * size + x;
            if (z <= depth[dst]) continue;
            const float u = wa * a.u + wb * b.u + wc * c.u;
            const float v = wa * a.v + wb * b.v + wc * c.v;
            const auto sx = uint32_t((u - std::floor(u)) * image.width) % image.width;
            const auto sy = uint32_t((v - std::floor(v)) * image.height) % image.height;
            const size_t src = (size_t(sy) * image.width + sx) * 4;
            if (image.rgba[src + 3] <= 16) continue;
            std::copy_n(image.rgba.data() + src, 4, out.rgba.data() + dst * 4);
            depth[dst] = z;
        }
    }
    return out;
}

struct Spec { const char* id; const char* file; uint32_t asset; bool model; };
constexpr Spec kSpecs[] = {
    {"powerup-map", "MN/mnu4.HIP", 0x30e9abe8, false},
    {"powerup-shovel", "H0/h001.HIP", 0x4a820360, true},
    {"powerup-springs", "F0/f010.HIP", 0xe9370e78, true},
    {"powerup-helmet", "E0/e009.HIP", 0x11b669cb, true},
    {"powerup-lamp", "E0/e002.HIP", 0x94eadb02, true},
    {"powerup-slippers", "E0/e002.HIP", 0x384a452e, true},
    {"powerup-knight-armor", "R0/r004.HIP", 0xf1e7f750, true},
    {"powerup-galoshes", "O0/o008.HIP", 0xeca5a565, true},
    {"powerup-super-smash", "L0/l017.HIP", 0x83aa236f, true},
    {"powerup-super-sonic-smash", "C0/c007.HIP", 0x9537d9c0, true},
    {"powerup-umbrella", "G0/g009.HIP", 0x3b5c55a1, true},
    {"powerup-plunger-boots", "P0/p003.HIP", 0x303d31a6, true},
    {"powerup-bubblegum", "W0/w028.HIP", 0x99953a16, true},
    {"powerup-soap-bubbles", "B0/b004.HIP", 0x7f5c4ad5, true},
    {"boss-black-knight", "H0/h003.HIP", 0xeac7b592, false},
    {"boss-green-ghost", "H0/h003.HIP", 0x113c8d26, false},
    {"boss-redbeard", "H0/h003.HIP", 0x128b06fd, false},
    {"boss-mastermind", "H0/h003.HIP", 0x9709f2f0, false},
    {"all-snacks", "MN/mnu4.HIP", 0x2aa0aec6, false},
    {"all-warps", "MN/mnu4.HIP", 0xddb2694c, false},
};

bool WriteImage(const std::filesystem::path& path, const Image& image) {
    static std::atomic<uint64_t> sequence{0};
#ifdef _WIN32
    const auto pid = _getpid();
#else
    const auto pid = getpid();
#endif
    const auto temp = path.parent_path() / (path.filename().string() + "." + std::to_string(pid) + "." +
                                            std::to_string(sequence.fetch_add(1)) + ".tmp");
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        const uint8_t header[] = {'F', 'W', 'A', 'I', uint8_t(image.width >> 8), uint8_t(image.width),
                                  uint8_t(image.height >> 8), uint8_t(image.height)};
        if (out) {
            out.write(reinterpret_cast<const char*>(header), sizeof(header));
            out.write(reinterpret_cast<const char*>(image.rgba.data()), std::streamsize(image.rgba.size()));
            out.close();
        }
        if (!out) { std::error_code ec; std::filesystem::remove(temp, ec); return false; }
    }
#ifdef _WIN32
    const bool ok = MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
#else
    std::error_code ec;
    std::filesystem::rename(temp, path, ec);
    const bool ok = !ec;
#endif
    if (!ok) { std::error_code ec; std::filesystem::remove(temp, ec); }
    return ok;
}

} // namespace

bool ReadCached(const std::filesystem::path& path, Image& image) {
    Bytes bytes;
    if (!ReadFile(path, bytes, 8 + 1024 * 1024 * 4) || bytes.size() < 8 ||
        std::memcmp(bytes.data(), "FWAI", 4) != 0) return false;
    const uint32_t width = Be16(bytes.data() + 4), height = Be16(bytes.data() + 6);
    if (!width || !height || width > 1024 || height > 1024 || bytes.size() != 8 + size_t(width) * height * 4)
        return false;
    image = {width, height, Bytes(bytes.begin() + 8, bytes.end())};
    return true;
}

bool Generate(const std::filesystem::path& disc, const std::filesystem::path& cache, std::string& error) {
    error.clear();
    // Icons only change with the cache version, so a complete cache is not rebuilt at every start.
    bool cached = true;
    for (const auto& spec : kSpecs) {
        Image image;
        if (!ReadCached(cache / (std::string(spec.id) + ".rgba"), image)) { cached = false; break; }
    }
    if (cached) return true;
    std::error_code ec;
    std::filesystem::create_directories(cache, ec);
    if (ec) { error = "Cannot create icon cache: " + ec.message(); return false; }
    Bytes boot;
    std::vector<Asset> bootAssets;
    if (!ReadFile(disc / "files" / "boot.HIP", boot) || !HipAssets(boot, bootAssets)) {
        error = "Cannot read boot.HIP for achievement icons"; return false;
    }
    std::string current;
    Bytes data;
    std::vector<Asset> assets;
    bool ok = true;
    for (const auto& spec : kSpecs) {
        if (current != spec.file) {
            current = spec.file;
            assets.clear();
            if (!ReadFile(disc / "files" / std::filesystem::path(current), data) || !HipAssets(data, assets))
                assets.clear();
        }
        const Asset* asset = nullptr;
        for (const auto& a : assets) if (a.id == spec.asset && a.size && a.type == (spec.model ? "MODL" : "RWTX")) { asset = &a; break; }
        Image image;
        Model model;
        bool decoded = asset && (spec.model ? (ParseModel(data, assets, *asset, boot, bootAssets, model) && (image = Render(model), true))
                                             : Texture(data, *asset, image));
        if (decoded && spec.model) {
            decoded = false;
            for (size_t i = 3; i < image.rgba.size(); i += 4) {
                if (image.rgba[i] != 0) { decoded = true; break; }
            }
        }
        if (!decoded || !WriteImage(cache / (std::string(spec.id) + ".rgba"), image)) {
            if (!error.empty()) error += "; ";
            error += spec.id;
            ok = false;
        }
    }
    if (!ok) error = "Could not generate achievement icons: " + error;
    return ok;
}

} // namespace no100f_achievement_icons
