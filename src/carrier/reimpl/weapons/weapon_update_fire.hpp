// Weapon_UpdateFire (0x0051a880) — reimplementation.
//
// STATUS: transcribed (2026-12-22) from the disassembly; not live-verified yet.
// Ghidra plate: Weapon_UpdateFire. Notes: docs/reverse_engineering/weapon_fire.md,
// docs/weapons.md.
// Original: __stdcall(rw, weapon, dt), ret 0xc; called per weapon per frame
// from WeaponSystem_UpdateWeapons (0x0051d0e9), after the attachment flush.
// Entry: game::Weapon_UpdateFire (hooks/reimpl.cpp).
//
// Per weapon: counts the refire timer down; checks the owner's inventory
// (the weapon in hand, nothing busy or switching); follows another weapon's
// aim point (aim_source); for human-held weapons steps the mounted mode and
// the minimum-shot message; updates scatter; recomputes the aim direction
// from the muzzle toward the aim point (human-held: only in stance 2), with
// the lobbed-mode pitch, the human-state override angles and the animation's
// clamped aim angle; then, with the trigger held, gates the shot: the aim
// direction within MaxAimAngle of the muzzle's forward axis and (player) the
// aim-ready bit the stance-raise animation sets; fires through
// Weapon_FireShot, handles release-after-shot and the needs-reload bit.
//
// VR (weapons::barrel_aim, the owner holds the weapon in a tracked hand): the
// aim direction is the muzzle's forward axis (the barrel), computed every
// frame the stock code would recompute it, without the stance-2 requirement;
// the lobbed-mode pitch and the override angles don't rewrite it; the shot
// gate drops the aim-ready bit. Two hands (weapons::held_in_hand): the owner
// inventory gate passes any of the VR player's in-hand guns (link flag 1),
// not only inv +0 / the busy weapon, so each hand's gun fires on its own
// trigger (inv +0x24 and flags & 6 still apply). The angle gate then always passes, so the
// weapon fires down its barrel on the trigger.
//
// Deviations: the stack buffer the original shares between the minimum-shot
// message, the muzzle pose and the mounted mode's output starts zeroed (the
// original reads it uninitialised when the aim wasn't recomputed this frame);
// a missing aim-source record or a missing FUN_00685b90 match returns instead
// of dereferencing null.
//
// Calls (original): ComponentStore_Find, Vec3_NotEqual, PhysicsActor kind
// (vt 0xe0), WeaponLaser_UpdateState, EventQueue28_Post, Weapon_UpdateScatter (reimplemented,
// weapon_scatter.hpp: the VR range rule),
// FUN_004e0c90, Weapon_GetMuzzlePose, Vector_Normalize, Pose_SetIdentity,
// Vec3_Heading, Quat_RotateYaw, Quat_RotatePitch, Pose_RotateVector,
// Vec3_RotateYaw, Float_SinTable, PhysicsActor_GetRig, Hardpoint_Find,
// Vec3_Pitch, Relation_GetRecordOrDefault, WeaponLaser_UpdatePose, Pose_Forward, FUN_004d54b0,
// Weapon_CanFireNow, FUN_00685b90, Weapon_FireShot, Weapon_ReleaseTrigger,
// Relation_Contains (InfiniteAmmo).
// Writes: the RuntimeWeapon record; human-state +0x1c / +0x24.
#pragma once

#include <cstdint>

#include "game/weapons.hpp"

namespace mc2vr::reimpl {

void Weapon_UpdateFire(game::RuntimeWeapon *rw, uint32_t weapon, float dt);

} // namespace mc2vr::reimpl
