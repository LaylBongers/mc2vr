// Player_ComputeThrowVelocity (0x0069b930) — reimplementation (no entry).
//
// STATUS: transcribed (2026-12-26) from the disassembly. Live (2026-12-26):
// the body slots' throws (grenades 12.9-14.1 m/s, C4 6.5 m/s, docs/secondary_slot.md).
// Ghidra plate: Player_ComputeThrowVelocity. Notes:
// docs/reverse_engineering/explosives.md ("The throw"), docs/body_slots.md.
// Original: EAX = the thrown weapon, ECX = the out direction (vec3),
// cdecl(player, float *speed). Callers: ControllerPlayer_UpdateOnFoot's LB
// block (press: Weapon_SetAimDir before the pull; release: Weapon_SetAimDir
// and Weapon_ReleaseTrigger(weapon, speed)) and its RT block. Plaintext; the
// stock callers keep the original.
//
// The throw from an aim direction and the weapon's WeaponThrown row (store
// 0x017bb9a8; none: direction (0, -1, 0), speed 0): the aim normalized,
// pitch = asin(aim.y); the direction re-pitched to pitch + ThrowAngle
// (degrees), clamped to +-pi/2 (its horizontal part scaled to the cosine, y =
// the sine); the speed a smoothstep, on the AIM pitch in degrees, between
// VelocityLowest and VelocityMiddle below PitchMiddle, else VelocityMiddle
// and VelocityHighest (the original compares PitchMiddle with the pitch in
// radians to pick the half: transcribed; PitchMiddle is 0 in every row);
// x 1/7 unless the player's +0 is 1. An aim with no horizontal part (under
// 1e-4) keeps its direction and pitch 0.
//
// VR (the body slots, vr/body_slot): the aim direction is a parameter, the tracked
// hand's, instead of the player's aim ray (player +0x13c).
//
// Deviations: sinf / cosf instead of the engine's 8192-entry sine table (its
// quantisation, about 0.04 degrees).
//
// Calls (original): ComponentStore_Find. Writes: nothing (the outputs).
#pragma once

#include <cstdint>

namespace mc2vr::reimpl {

void Player_ComputeThrowVelocity(const uint8_t *player, uint32_t weapon, const float aim[3], float dir[3],
                                 float *speed);

} // namespace mc2vr::reimpl
