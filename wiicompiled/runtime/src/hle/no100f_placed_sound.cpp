// The game's "play a sound at a position", fn_8003CEE4, which is empty in the GameCube game: see
// hle/no100f_placed_sound.h (issue 297).
#include "abi_bridge.h"
#include "hle/no100f_placed_sound.h"
#include "hle_stubs.h"
#include "memory.h"
#include "music_attenuation.h"
#include "ppc_runtime.h"

#include <bit>

// The game's own sound engine, kept translated.
extern "C" void func_800D98C8(CpuContext* ctx);  // sound info of an id
extern "C" void func_800D8E8C(CpuContext* ctx);  // a free sound record, or a less important sound's
extern "C" void func_800D8834(CpuContext* ctx);  // start the voice of a filled record

namespace {

struct GuestEngine {
    CpuContext* ctx;

    uint32_t Read32(uint32_t address) const { return Memory::Read32(address); }
    void Write32(uint32_t address, uint32_t value) const { Memory::Write32(address, value); }
    void Write16(uint32_t address, uint16_t value) const { Memory::Write16(address, value); }
    void WriteFloat(uint32_t address, float value) const { Memory::Write32(address, std::bit_cast<uint32_t>(value)); }

    uint32_t Lookup(uint32_t id) const {
        ctx->gpr[3] = id;
        func_800D98C8(ctx);
        return static_cast<uint32_t>(ctx->gpr[3]);
    }
    uint32_t Allocate(uint32_t priority, uint32_t flags) const {
        ctx->gpr[3] = priority;
        ctx->gpr[4] = flags;
        func_800D8E8C(ctx);
        return static_cast<uint32_t>(ctx->gpr[3]);
    }
    void Start(uint32_t record) const {
        ctx->gpr[3] = record;
        func_800D8834(ctx);
    }
    void SetVolume(uint32_t index, uint32_t serial, float volume) const {
        MusicAttenuation::SetSoundVolume(index, serial, volume);
    }
};

}  // namespace

extern "C" void No100f_PlaySoundAt(CpuContext* ctx) {
    No100fPlacedSound::Request request{};
    request.id = static_cast<uint32_t>(ctx->gpr[3]);
    request.priority = static_cast<uint32_t>(ctx->gpr[4]);
    request.flags = static_cast<uint32_t>(ctx->gpr[5]);
    request.position = static_cast<uint32_t>(ctx->gpr[6]);
    request.volume = static_cast<float>(ctx->fpr[1].d);
    request.pitch = static_cast<float>(ctx->fpr[2].d);
    request.radius = static_cast<float>(ctx->fpr[3].d);
    ctx->gpr[3] = No100fPlacedSound::Play(request, GuestEngine{ctx});
}
REGISTER_NATIVE_FUNCTION_AS(0x8003CEE4, No100f_PlaySoundAt, "No100f_PlaySoundAt");
