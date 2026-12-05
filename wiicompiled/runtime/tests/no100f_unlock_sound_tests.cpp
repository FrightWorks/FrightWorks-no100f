#include "no100f_unlock_sound.h"
#include "audio_effect_mix.h"

#include <cstring>
#include <iostream>
#include <stdexcept>
#include <tuple>
#include <vector>

using namespace no100f_unlock_sound;
using no100f_hip::Bytes;

namespace {
void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void Put32(Bytes& out, size_t at, uint32_t v) {
    out[at] = uint8_t(v >> 24); out[at + 1] = uint8_t(v >> 16); out[at + 2] = uint8_t(v >> 8); out[at + 3] = uint8_t(v);
}
void Put16(Bytes& out, size_t at, uint16_t v) { out[at] = uint8_t(v >> 8); out[at + 1] = uint8_t(v); }

Bytes Header(uint32_t samples, uint32_t rate) {
    Bytes h(0x60, 0);
    Put32(h, 0, samples);
    Put32(h, 4, (samples + 13) / 14 * 16);
    Put32(h, 8, rate);
    Put16(h, 0x1C + 2 * 2, 2048);  // coefficient pair 1 = (1.0, 0): each sample adds to the last
    return h;
}

// Two frames: scale 2 with no prediction, then scale 1 adding to the previous sample.
const Bytes kAdpcm = {0x01, 0x12, 0x34, 0x56, 0x7F, 0xF8, 0x00, 0x00,
                      0x10, 0x11, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};

Bytes Hip(const std::vector<std::tuple<uint32_t, const char*, Bytes>>& assets) {
    const size_t entries = assets.size();
    Bytes out(8 + 8 + entries * (8 + 24), 0);
    std::memcpy(out.data(), "HIPA", 4);
    std::memcpy(out.data() + 8, "ATOC", 4);
    Put32(out, 12, uint32_t(entries * (8 + 24)));
    size_t at = 16;
    for (const auto& [id, type, data] : assets) {
        std::memcpy(out.data() + at, "AHDR", 4);
        Put32(out, at + 4, 24);
        Put32(out, at + 8, id);
        std::memcpy(out.data() + at + 12, type, 4);
        at += 32;
    }
    // The asset data, in a block of its own like the game's STRM.
    size_t total = 0;
    for (const auto& asset : assets) total += std::get<2>(asset).size();
    out.insert(out.end(), {'S', 'T', 'R', 'M', 0, 0, 0, 0});
    Put32(out, out.size() - 4, uint32_t(total));
    at = 16;
    for (const auto& [id, type, data] : assets) {
        Put32(out, at + 16, uint32_t(out.size()));
        Put32(out, at + 20, uint32_t(data.size()));
        out.insert(out.end(), data.begin(), data.end());
        at += 32;
    }
    return out;
}
} // namespace

int main() {
    try {
        Pcm pcm;
        const Bytes header = Header(28, 22050);
        Require(DecodeDsp(header.data(), kAdpcm.data(), kAdpcm.size(), pcm), "decodes");
        Require(pcm.rate == 22050 && pcm.samples.size() == 28, "rate and length from the header");
        const int16_t first[] = {2, 4, 6, 8, 10, 12, 14, -2, -2, -16, 0, 0, 0, 0};
        for (int i = 0; i < 14; ++i) Require(pcm.samples[i] == first[i], "scaled nibbles, rounding down");
        Require(pcm.samples[14] == 1 && pcm.samples[15] == 2 && pcm.samples[16] == 2 && pcm.samples[27] == 2,
                "the predictor adds the previous sample");
        Require(!DecodeDsp(header.data(), kAdpcm.data(), 8, pcm), "data shorter than the header says is refused");
        Bytes otherFormat = header;
        Put16(otherFormat, 14, 1);
        Require(!DecodeDsp(otherFormat.data(), kAdpcm.data(), kAdpcm.size(), pcm), "a non-ADPCM format is refused");

        const uint32_t id = kSoundId;
        Bytes table(4, 0);  // the table's own header, then [DSP header][id] per sound
        Put32(table, 0, 1);
        table.insert(table.end(), header.begin(), header.end());
        table.resize(table.size() + 4);
        Put32(table, table.size() - 4, id);
        std::string error;
        Require(FromBootHip(Hip({{0x11111111, "SND ", Bytes(16, 0)}, {id, "SND ", kAdpcm}, {0x7AB6743A, "SNDI", table}}),
                            id, pcm, error) && pcm.samples.size() == 28 && pcm.samples[0] == 2,
                "finds the sound and its settings in boot.HIP");
        Require(!FromBootHip(Hip({{id, "SND ", kAdpcm}}), id, pcm, error) && !error.empty(),
                "no sound table: no sound");
        Require(!FromBootHip(Hip({{0x7AB6743A, "SNDI", table}}), id, pcm, error), "no sound data: no sound");
        Require(!FromBootHip(Bytes{'n', 'o', 'p', 'e', 0, 0, 0, 0}, id, pcm, error), "not a HIP file");
        {
            const int16_t sound[] = {1000, 2000, 3000, 30000};
            int16_t out[10] = {100, -100, 0, 0, 0, 0, 30000, 30000, 7, 7};
            double pos = 0.0;
            Require(AudioEffectMix::MixMonoIntoStereo(sound, 4, pos, 0.5, 1.0f, out, 3), "still playing");
            Require(out[0] == 1100 && out[1] == 900, "added to both channels of the game's sound");
            Require(out[2] == 1500 && out[3] == 1500, "halfway between two samples");
            Require(out[4] == 2000, "resampled at the output rate");
            pos = 2.0;
            Require(!AudioEffectMix::MixMonoIntoStereo(sound, 4, pos, 1.0, 0.5f, out + 6, 2), "ends after the last sample");
            Require(out[6] == 31500 && out[7] == 31500, "scaled by the volume");
            Require(out[8] == 7 + 15000, "last sample, then nothing more");
            int16_t loud[2] = {30000, -30000};
            double start = 3.0;
            AudioEffectMix::MixMonoIntoStereo(sound, 4, start, 1.0, 1.0f, loud, 1);
            Require(loud[0] == 32767 && loud[1] == 0, "saturates instead of wrapping");
        }
        std::cout << "no100f_unlock_sound_tests: ok\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAILED: " << e.what() << '\n';
        return 1;
    }
}
