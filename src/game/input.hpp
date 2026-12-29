// The logical pad layer (docs/reverse_engineering/pad_input.md): pad states,
// logical button ids, and the original functions the carrier calls.
#pragma once

#include <cstddef>
#include <cstdint>

#include "game/function.hpp"
#include "game/global.hpp"

namespace mc2vr::game {

// Logical button ids (the XInput preset; pad_input.md).
namespace pad_id {
inline constexpr int kDpadUp = 1, kDpadDown = 2, kDpadLeft = 3, kDpadRight = 4;
inline constexpr int kY = 5, kA = 6, kX = 7, kB = 8;
// The stick half-axes (one byte each, the deflection 0..255; both XInput
// presets 0 and 9 bind them alike, PadState_ReadDevice): the move stick left,
// right, up, down (Input_GetAxis(9, 10) is left − right: the model's +X is
// the character's left; (0xb, 0xc) up − down, +Z forward); the look stick
// left 0xd, right 0xe, up 0xf, down 0x10.
inline constexpr int kMoveLeft = 9, kMoveRight = 0xa, kMoveUp = 0xb, kMoveDown = 0xc;
inline constexpr int kLookLeft = 0xd, kLookRight = 0xe, kLookUp = 0xf, kLookDown = 0x10;
inline constexpr int kLT = 0x11, kLB = 0x12, kL3 = 0x13, kRT = 0x14, kRB = 0x15, kR3 = 0x16;
inline constexpr int kStart = 0x17, kBack = 0x18;
inline constexpr int kCount = 0x1a;
}  // namespace pad_id

// A pad's logical state (0x014a2840 + pad * 0x80; the previous frame's copy at
// 0x014a2a40 + pad * 0x80).
struct PadState {
    uint8_t value[pad_id::kCount];  // +0x00 analog 0..255 per id; > 0x80 = down; [0] is always 0xff
    uint8_t any_input;              // +0x1a
    uint8_t x1b[0x20 - 0x1b];
    uint64_t pressed;               // +0x20 this frame
    uint64_t held;                  // +0x28
    uint64_t released;              // +0x30 this frame
    uint8_t x38[0x80 - 0x38];
};
static_assert(offsetof(PadState, pressed) == 0x20 && offsetof(PadState, held) == 0x28 &&
              offsetof(PadState, released) == 0x30 && sizeof(PadState) == 0x80);

using g_PadStates = GlobalArray<PadState, 0x014a2840u, 4>;
using g_PadAnyInput = Global<uint8_t, 0x014a2830u>;      // set by Input_FrameUpdate when any pad byte 1..0x19 is nonzero
using g_PadInputActive = Global<uint8_t, 0x014a281cu>;   // latched: pad input seen
using g_PadInputDevice = Global<uint32_t, 0x014a2818u>;  // 0 none, 1 / 2 (by the object below's +0x3b4)
using g_PadDeviceOwner = Global<uint8_t *, 0x00ed2b1cu>;

// What a mode queries the pad through (the player's at player +0x38): the
// pad and the ids enabled for this mode (set per PlayerMode before its
// controls, docs/reverse_engineering/player_modes.md).
struct InputBinding {
    uint8_t x0[8];
    PadState *pad;   // +0x08 (none: every query reads 0 / false)
    uint8_t xc[4];
    uint64_t mask;   // +0x10 the enabled ids (bit = 1 << id)
};
static_assert(offsetof(InputBinding, pad) == 0x08 && offsetof(InputBinding, mask) == 0x10);

// The binding's queries (pad_input.md "Pad state"; their tails are
// SecuROM-mutated, so they are called and redirected at call sites, never
// hooked):
// (byte[idPos] - byte[idNeg]) / 255 when the pad exists and both ids are
// enabled (id 0x1a as idNeg: no negative side, always enabled), else 0.
inline constexpr Function<float(InputBinding *binding, int id_pos, int id_neg)> Input_GetAxis{
    "Input_GetAxis", 0x005edbe0u, {STK, STK, STK}, RET_XMM0, Pops{12}};
// The id's pressed / released bit this frame (pad +0x20 / +0x30) when the
// pad exists and the id is enabled.
inline constexpr Function<bool(InputBinding *binding, int id)> Input_WasPressed{
    "Input_WasPressed", 0x004b86d0u, {EAX, ECX}};
inline constexpr Function<bool(InputBinding *binding, int id)> Input_WasReleased{
    "Input_WasReleased", 0x004b8710u, {EAX, ECX}};
// The id's held bit (pad +0x28) when the pad exists and the id is enabled.
// Called through its thunk (jmp [0x024dc9ec], runtime target Input_IsDown
// 0x00591520, whose body is mutated).
inline constexpr Function<bool(InputBinding *binding, int id)> thunk_Input_IsDown{
    "thunk_Input_IsDown", 0x004be0a0u, {EAX, ECX}};

// PadState_UpdateMasks (0x004fb2b0, ESI = pad state; reimplemented:
// reimpl/input/pad_masks.hpp). One call site, 0x004fb723 in Input_FrameUpdate.
inline constexpr Function<void(PadState *pad)> PadState_UpdateMasks{"PadState_UpdateMasks", 0x004fb2b0u, {ESI}};

}  // namespace mc2vr::game
