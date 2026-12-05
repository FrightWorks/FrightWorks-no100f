#pragma once

// The achievement unlock sound: the game's own sndfx_pu_token, read from the player's disc (boot.HIP) and played by
// the runtime on its own audio stream. The game's sound code and memory are never touched, so netplay and the
// determinism checks don't see it.

#include "no100f_hip.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace no100f_unlock_sound {

inline constexpr uint32_t kSoundId = 0x197BB0D3;  // sndfx_pu_token in boot.HIP

struct Pcm {
    uint32_t rate = 0;
    std::vector<int16_t> samples;  // mono
};

// GameCube DSP-ADPCM: 8-byte frames of a predictor/scale byte and 14 4-bit samples. `header` is the 0x60-byte DSP
// header (big-endian: sample count, nibble count, rate, loop flag, format, ..., 16 coefficients at 0x1C, the initial
// history at 0x40).
inline bool DecodeDsp(const uint8_t* header, const uint8_t* data, size_t size, Pcm& out) {
    using no100f_hip::Be16;
    using no100f_hip::Be32;
    const uint32_t samples = Be32(header), rate = Be32(header + 8);
    const uint16_t format = Be16(header + 14);
    if (format != 0 || rate < 4000 || rate > 96000 || samples == 0 || samples > 10 * 96000) return false;
    if ((size_t(samples) + 13) / 14 * 8 > size) return false;
    int16_t coefs[16];
    for (int i = 0; i < 16; ++i) coefs[i] = int16_t(Be16(header + 0x1C + i * 2));
    int32_t h1 = int16_t(Be16(header + 0x40)), h2 = int16_t(Be16(header + 0x42));
    out.rate = rate;
    out.samples.clear();
    out.samples.reserve(samples);
    for (size_t frame = 0; out.samples.size() < samples; frame += 8) {
        const uint8_t ps = data[frame];
        const int32_t scale = 1 << (ps & 0xF);
        const int32_t c1 = coefs[((ps >> 4) & 7) * 2], c2 = coefs[((ps >> 4) & 7) * 2 + 1];
        for (int i = 0; i < 14 && out.samples.size() < samples; ++i) {
            const uint8_t byte = data[frame + 1 + i / 2];
            int32_t nibble = (i & 1) ? (byte & 0xF) : (byte >> 4);
            if (nibble >= 8) nibble -= 16;
            const int32_t value = std::clamp((nibble * scale * 2048 + 1024 + c1 * h1 + c2 * h2) >> 11, -32768, 32767);
            out.samples.push_back(int16_t(value));
            h2 = h1;
            h1 = value;
        }
    }
    return true;
}

// boot.HIP's sound table (the SNDI asset) holds one 0x60-byte DSP header per resident sound, each followed by that
// sound's asset id; the SND asset with that id is the ADPCM data.
inline bool FromBootHip(const no100f_hip::Bytes& boot, uint32_t id, Pcm& out, std::string& error) {
    std::vector<no100f_hip::Asset> assets;
    if (!no100f_hip::Assets(boot, assets)) { error = "boot.HIP is not readable"; return false; }
    const no100f_hip::Asset* data = nullptr;
    for (const auto& a : assets)
        if (a.id == id && a.type == "SND ") data = &a;
    if (!data) { error = "the unlock sound is not in boot.HIP"; return false; }
    for (const auto& table : assets) {
        if (table.type != "SNDI") continue;
        const uint8_t* base = boot.data() + table.offset;
        for (size_t at = 0x60; at + 4 <= table.size; at += 4) {
            if (no100f_hip::Be32(base + at) != id) continue;
            const uint8_t* header = base + at - 0x60;
            // The header must describe exactly this asset: nibble count = 2 x its bytes (minus padding).
            const uint32_t nibbles = no100f_hip::Be32(header + 4);
            if (nibbles == 0 || nibbles / 2 > data->size) continue;
            if (DecodeDsp(header, boot.data() + data->offset, data->size, out)) return true;
        }
    }
    error = "the unlock sound's settings are not in boot.HIP";
    return false;
}

// At startup, off the game thread: decode the sound from the disc. Quietly no sound if that fails.
void Load(const std::filesystem::path& disc);
// Any thread: play it (once loaded), mixed into the game's output: follows mute, the master volume and the sound
// effects slider.
void Play();

} // namespace no100f_unlock_sound
