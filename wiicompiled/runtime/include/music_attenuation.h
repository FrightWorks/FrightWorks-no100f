#pragma once

#include <cstdint>

namespace MusicAttenuation {

// Enables the optional external-media integration (Windows media sessions,
// Core Audio output activity on macOS, or MPRIS over D-Bus on Linux).
// The monitor is started lazily the first time
// this is enabled.
void SetEnabled(bool enabled) noexcept;
void SetMusicVolume(float volume) noexcept;
void SetSoundEffectsVolume(float volume) noexcept;
// On top of the sound effects volume.
void SetFootstepsVolume(float volume) noexcept;
void SetUiVolume(float volume) noexcept;
void SetVoicesVolume(float volume) noexcept;
bool IsExternalMediaPlaying() noexcept;
bool IsMediaControlAvailable() noexcept;
bool IsMediaControlInitializationComplete() noexcept;

// A sound's own volume (linear, 1 = full) for the sound record's play with this serial: the game's engine stores one
// per sound but never applies it. Sounds without one play at full. Called on the guest thread.
void SetSoundVolume(uint32_t recordIndex, uint32_t serial, float volume) noexcept;

// Native MIXAdjustFader (0x800DD2A0) for the game's sound engine: applies the delta and the
// voice's category volume (music, sound effects, footsteps, menus, voices) and own volume as a fader offset.
void AdjustMixFader(uint32_t voice, int32_t delta);

} // namespace MusicAttenuation
