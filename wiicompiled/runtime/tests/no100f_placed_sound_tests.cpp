#include "hle/no100f_placed_sound.h"

#include <cstring>
#include <iostream>
#include <stdexcept>
#include <unordered_map>

using namespace No100fPlacedSound;

static void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

namespace {
constexpr uint32_t kInfo = 0x8024D4D0u, kSpot = 0x80500000u, kIndex = 9;
constexpr uint32_t kRecord = kSoundRecords + kIndex * kRecordStride;

struct Guest {
    std::unordered_map<uint32_t, uint32_t> mem;  // one entry per field address, whatever its width
    uint32_t info = kInfo, allocated = kIndex;
    uint32_t askedPriority = 0, askedFlags = 0, started = 0, volumeSerial = 0;
    float volume = -1.0f;
    bool volumeSetAtStart = false;

    Guest() {
        mem[kSerialCounter] = 41;
        mem[kInfo + kInfoNumber] = kFirstSampleNumber + 3;
        mem[kInfo + kInfoLength] = 12345;
        mem[kSpot] = 0x41000000u, mem[kSpot + 4] = 0x42000000u, mem[kSpot + 8] = 0x43000000u;
        mem[kRecord + kEntity] = 0x80601235u;  // left by an entity sound that used this record before
        mem[kRecord + kFollow] = 0x80700000u;
    }
    uint32_t Read32(uint32_t a) { return mem[a]; }
    void Write32(uint32_t a, uint32_t v) { mem[a] = v; }
    void Write16(uint32_t a, uint16_t v) { mem[a] = v; }
    void WriteFloat(uint32_t a, float v) { std::memcpy(&mem[a], &v, 4); }
    float Float(uint32_t a) {
        float v;
        std::memcpy(&v, &mem[a], 4);
        return v;
    }
    uint32_t Lookup(uint32_t) { return info; }
    uint32_t Allocate(uint32_t priority, uint32_t flags) {
        askedPriority = priority, askedFlags = flags;
        return allocated;
    }
    void SetVolume(uint32_t index, uint32_t serial, float v) {
        Require(index == kIndex, "volume goes to the allocated record");
        volumeSerial = serial, volume = v;
    }
    void Start(uint32_t record) { started = record, volumeSetAtStart = volume >= 0.0f; }
};

// A footstep as the game asks for it (fn_800AA8B0).
constexpr Request kStep{0xF65BCDC2u, 0, 2, kSpot, 0.25f, 0.0f, 25.0f};
}  // namespace

int main() {
    try {
        {
            Guest g;
            Require(Play(kStep, g) == 42, "returns the next serial");
            Require(g.mem[kSerialCounter] == 42 && g.mem[kRecord + kSerial] == 42, "the serial is stored");
            Require(g.askedPriority == 8 && g.mem[kRecord + kPriority] == 8, "priority 0 is raised to one AX plays");
            Require(g.askedFlags == kSample, "the caller's kind bits are dropped");
            Require(g.mem[kRecord + kFlags] == (kPlaying | kSample | kPositioned), "playing, sample, positioned");
            Require(g.mem[kRecord + kId] == kStep.id && g.mem[kRecord + kLength] == 12345 &&
                        g.mem[kRecord + kInfoIndex] == kFirstSampleNumber + 3, "id and sound info");
            Require(g.mem[kRecord + kEntity] == 0 && g.mem[kRecord + kFollow] == 0, "no owner, nothing to follow");
            Require(g.mem[kRecord + kPosition] == 0x41000000u && g.mem[kRecord + kPosition + 4] == 0x42000000u &&
                        g.mem[kRecord + kPosition + 8] == 0x43000000u, "position copied");
            Require(g.Float(kRecord + kVolume) == 0.25f && g.Float(kRecord + kRadiusSquared) == 625.0f, "volume, radius");
            Require(g.started == kRecord && g.volumeSetAtStart && g.volumeSerial == 42 && g.volume == 0.25f,
                    "volume is known before the voice starts");
        }
        {
            Guest g;  // a sound that follows its position, on a disc stream, heard everywhere
            g.mem[kInfo + kInfoNumber] = 7;
            Request r = kStep;
            r.priority = 128, r.flags = 0x14 | 0x100, r.radius = 0.0f;
            Play(r, g);
            Require(g.askedPriority == 128, "other priorities are kept");
            Require(g.mem[kRecord + kFlags] == (kPlaying | kStream | kPositioned | kFollowPosition | 0x100), "stream flags");
            Require(g.mem[kRecord + kFollow] == kSpot, "follows the caller's position");
            Require(g.Float(kRecord + kRadiusSquared) == kWholeLevelRadiusSquared, "radius 0 is the whole level");
        }
        {
            Guest g;
            g.info = 0;
            Require(Play(kStep, g) == kNoSuchSound && g.started == 0 && g.mem[kSerialCounter] == 41, "unknown sound");
            Guest full;
            full.allocated = kNoFreeVoice;
            Require(Play(kStep, full) == kNoFreeVoice && full.started == 0 && full.mem[kSerialCounter] == 41, "no voice");
        }
        {
            Guest g;
            const auto read32 = [&](uint32_t a) { return g.Read32(a); };
            g.mem[kStepSounds + (kStepSoundCount - 1) * 4] = kStep.id;
            Require(IsStepSound(kStep.id, read32), "a surface's step sound");
            Require(!IsStepSound(kStep.id + 1, read32), "another sound");
            Require(!IsStepSound(0, read32), "surfaces without a step sound hold 0");
        }
    } catch (const std::exception& error) {
        std::cerr << "no100f_placed_sound_tests: " << error.what() << "\n";
        return 1;
    }
    std::cout << "no100f_placed_sound_tests passed\n";
    return 0;
}
