#pragma once
// Sounds played at a position (footsteps, breaking platforms, waterfalls): the body the GameCube game left out
// (issue 297).
//
// The engine has three ways to start a sound: 2D (fn_8003D074), on an entity (fn_8003CEEC) and at a position
// (fn_8003CEE4: id, volume, pitch, priority, flags, position, radius). On the GameCube the last one is only
// "return -1" (no such sound), so nothing that uses it is ever heard: Scooby's and the monsters' footsteps (which also
// drop the surface's step sound until the next level load on that -1) and every sound effect placed at a fixed spot.
// The PS2 game has the whole function (xSndPlay3D with an xVec3*, 0x19F8F0), and the sound records are the same, so
// this is that function on the GameCube engine's own helpers. What differs from the PS2's:
// - Priority: the engine gives the voice AX priority = priority / 8, and AX never runs a voice of priority 0. The
//   footsteps ask for 0, so it is raised to the lowest one that plays.
// - Volume: the GameCube engine's volume update (fn_800D928C) never reads the record's volume, so the caller passes it
//   to MusicAttenuation, which applies it with the volume sliders.
#include <cstdint>

namespace No100fPlacedSound {

constexpr uint32_t kSoundRecords = 0x80237E18u, kRecordStride = 0x48u;  // see music_attenuation.cpp
constexpr uint32_t kSerialCounter = 0x80237DFCu;                        // the last play serial given out

// Fields of a sound record.
constexpr uint32_t kId = 0x00, kSerial = 0x04, kEntity = 0x08, kFollow = 0x0C, kInfoIndex = 0x10, kFlags = 0x14,
                   kPriority = 0x16, kVolume = 0x18, kPitch = 0x1C, kLength = 0x20, kUnused24 = 0x24, kPosition = 0x28,
                   kRadiusSquared = 0x34;
// Record flags. The caller chooses from kCallerFlags; the rest say what kind of sound it is.
constexpr uint32_t kPlaying = 0x1, kSample = 0x2, kStream = 0x4, kPositioned = 0x8, kFollowPosition = 0x10;
constexpr uint32_t kCallerFlags = 0x710;
// Fields of the sound info the lookup returns.
constexpr uint32_t kInfoLength = 0x08, kInfoNumber = 0x64;
constexpr uint32_t kFirstSampleNumber = 0x1000;  // lower numbers are disc streams

constexpr uint32_t kNoSuchSound = 0xFFFFFFFFu, kNoFreeVoice = 0xFFFFFFFEu;
constexpr uint32_t kLowestPlayedPriority = 8;
constexpr float kWholeLevelRadiusSquared = 1000000.0f;  // the PS2's, for a radius of 0 or less

// The step sound of each surface, set when a level loads (fn_800ABAC0; 0 = none). Scooby's footsteps (fn_800AA8B0) and
// the monsters' (fn_800AA6BC) take theirs from here, and no effect placed in a level uses one of them.
constexpr uint32_t kStepSounds = 0x8023CD28u, kStepSoundCount = 23;

// read32: reads a guest address.
template <class Read32>
bool IsStepSound(uint32_t id, Read32&& read32) {
    if (id == 0) return false;
    for (uint32_t i = 0; i < kStepSoundCount; ++i)
        if (read32(kStepSounds + i * 4) == id) return true;
    return false;
}

struct Request {
    uint32_t id, priority, flags, position;  // position: guest address of 3 floats
    float volume, pitch, radius;
};

// Engine: Read32/Write16/Write32/WriteFloat on guest addresses, and the game's own functions
//   Lookup(id) -> sound info or 0, Allocate(priority, flags) -> record index or kNoFreeVoice, Start(record);
// SetVolume(index, serial, volume) is called before Start, which already sets the voice's first volume.
// Returns the play serial, or one of the two errors above, as the game's other two functions do.
template <class Engine>
uint32_t Play(const Request& request, Engine&& engine) {
    const uint32_t info = engine.Lookup(request.id);
    if (info == 0) return kNoSuchSound;

    const uint32_t kind = engine.Read32(info + kInfoNumber) >= kFirstSampleNumber ? kSample : kStream;
    const uint32_t flags = (request.flags & kCallerFlags) | kind;
    const uint32_t priority = request.priority < kLowestPlayedPriority ? kLowestPlayedPriority : request.priority;
    const uint32_t index = engine.Allocate(priority, flags);
    if (index == kNoFreeVoice) return kNoFreeVoice;

    const uint32_t record = kSoundRecords + index * kRecordStride;
    const uint32_t serial = engine.Read32(kSerialCounter) + 1;
    engine.Write32(kSerialCounter, serial);
    engine.Write32(record + kId, request.id);
    engine.Write32(record + kSerial, serial);
    engine.Write32(record + kEntity, 0);
    // The engine copies the position from here every frame while kFollowPosition is set.
    engine.Write32(record + kFollow, (flags & kFollowPosition) ? request.position : 0);
    engine.Write32(record + kInfoIndex, engine.Read32(info + kInfoNumber));
    engine.Write16(record + kFlags, static_cast<uint16_t>(flags | kPlaying | kPositioned));
    engine.Write16(record + kPriority, static_cast<uint16_t>(priority));
    engine.WriteFloat(record + kVolume, request.volume);
    engine.WriteFloat(record + kPitch, request.pitch);
    engine.Write32(record + kLength, engine.Read32(info + kInfoLength));
    engine.Write32(record + kUnused24, 0);
    for (uint32_t i = 0; i < 12; i += 4)
        engine.Write32(record + kPosition + i, engine.Read32(request.position + i));
    engine.WriteFloat(record + kRadiusSquared,
                      request.radius <= 0.0f ? kWholeLevelRadiusSquared : request.radius * request.radius);
    engine.SetVolume(index, serial, request.volume);
    engine.Start(record);
    return serial;
}

}  // namespace No100fPlacedSound
