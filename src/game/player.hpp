// The player object (docs/reverse_engineering/player_input.md): the fields the
// carrier uses and the lookup.
#pragma once

#include <cstdint>

#include "game/function.hpp"

namespace mc2vr::game {

// The player object with index i (0, 1; its +0x2c), or null. cdecl.
inline constexpr Function<uint8_t *(int index)> Player_GetByIndex{"Player_GetByIndex", 0x006cdc90u, {STK}};

namespace player {
inline constexpr uintptr_t kHuman = 0x20;        // u32 character handle
inline constexpr uintptr_t kPadState = 0x40;     // PadState* (the binding at +0x38: +8 = pad)
inline constexpr uintptr_t kActionId = 0x88;     // i32 context action (2 PickupWeapon, 3 TakeAmmo)
inline constexpr uintptr_t kActionTarget = 0x8c; // u32 handle
inline constexpr uintptr_t kNearbyCount = 0x468; // i32: nearby pickup candidates
inline constexpr uintptr_t kNearby = 0x46c;      // u32[]: their handles
}  // namespace player

}  // namespace mc2vr::game
