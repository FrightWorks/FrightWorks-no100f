#pragma once

// Mixing a host sound (the achievement unlock sound) into the game's output blocks. SDL won't bind a second stream to
// the device the game's output is opened on (SDL_OpenAudioDeviceStream), so the sound is added to the game's own
// samples before they are queued.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace AudioEffectMix {

// Adds `frames` frames of the mono sound `src` (from position `pos`, advancing `step` source samples per output frame,
// linear interpolation) times `gain` to interleaved stereo `lr`, saturating. False once the sound has ended.
inline bool MixMonoIntoStereo(const int16_t* src, size_t count, double& pos, double step, float gain, int16_t* lr,
                              size_t frames) {
    for (size_t f = 0; f < frames; ++f) {
        const size_t i = static_cast<size_t>(pos);
        if (i >= count) return false;
        const double frac = pos - static_cast<double>(i);
        const double next = i + 1 < count ? src[i + 1] : 0.0;
        const auto add = static_cast<int32_t>(std::lround((src[i] + (next - src[i]) * frac) * gain));
        for (int c = 0; c < 2; ++c) {
            int16_t& out = lr[f * 2 + c];
            out = static_cast<int16_t>(std::clamp<int32_t>(out + add, -32768, 32767));
        }
        pos += step;
    }
    return static_cast<size_t>(pos) < count;
}

} // namespace AudioEffectMix
