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

using g_PadAnyInput = Global<uint8_t, 0x014a2830u>;      // set by Input_FrameUpdate when any pad byte 1..0x19 is nonzero
using g_PadInputActive = Global<uint8_t, 0x014a281cu>;   // latched: pad input seen
using g_PadInputDevice = Global<uint32_t, 0x014a2818u>;  // 0 none, 1 / 2 (by the object below's +0x3b4)
using g_PadDeviceOwner = Global<uint8_t *, 0x00ed2b1cu>;

// PadState_UpdateMasks (0x004fb2b0, ESI = pad state; reimplemented:
// reimpl/input/pad_masks.hpp). One call site, 0x004fb723 in Input_FrameUpdate.
inline constexpr Function<void(PadState *pad)> PadState_UpdateMasks{"PadState_UpdateMasks", 0x004fb2b0u, {ESI}};

// The player object with index i (0, 1; its +0x2c), or null. cdecl.
inline constexpr Function<uint8_t *(int index)> Player_GetByIndex{"Player_GetByIndex", 0x006cdc90u, {STK}};

namespace player {
inline constexpr uintptr_t kHuman = 0x20;    // u32 character handle
inline constexpr uintptr_t kPadState = 0x40; // PadState* (the binding at +0x38: +8 = pad)
}  // namespace player

}  // namespace mc2vr::game
