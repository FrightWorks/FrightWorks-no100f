#include "no100f_unlock_sound.h"

#include "audio_backend.h"
#include "runtime_config.h"
#include "runtime_log.h"

#include <atomic>
#include <memory>

namespace no100f_unlock_sound {
namespace {
// Written once by Load, then only read.
std::shared_ptr<const Pcm> g_sound;
std::atomic<bool> g_loaded{false};
} // namespace

void Load(const std::filesystem::path& disc) {
    no100f_hip::Bytes boot;
    auto pcm = std::make_shared<Pcm>();
    std::string error;
    if (!no100f_hip::ReadFile(disc / "files" / "boot.HIP", boot)) {
        error = "boot.HIP is missing";
    } else if (FromBootHip(boot, kSoundId, *pcm, error)) {
        g_sound = std::move(pcm);
        g_loaded.store(true, std::memory_order_release);
        return;
    }
    RT_LOGF(RT_TAG_RUNTIME, "[achievements] No unlock sound: %s\n", error.c_str());
}

void Play() {
    if (!g_loaded.load(std::memory_order_acquire)) return;
    const float volume = RuntimeConfigFile::SoundEffectsVolume();
    RT_LOGF(RT_TAG_RUNTIME, "[achievements] unlock sound (sound effects volume %.2f)\n", volume);
    // Shares g_sound's samples: they live as long as the backend still plays them.
    AudioBackend::Instance().PlayEffect(std::shared_ptr<const std::vector<int16_t>>(g_sound, &g_sound->samples),
                                        g_sound->rate, volume);
}

} // namespace no100f_unlock_sound
