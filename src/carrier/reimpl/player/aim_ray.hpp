// Player_UpdateAimRay (0x006a25c0) — reimplementation.
//
// STATUS: transcribed (2026-12-22) from the disassembly; not live-verified yet.
// Ghidra plate: Player_UpdateAimRay. Notes:
// docs/reverse_engineering/player_input.md#aim-ray, docs/weapons.md.
// Original: stdcall(player, out aim point, dt), ret 0xc; one call site,
// 0x006a09f6 in Player_FrameUpdate (out = player +0x124), after the mode's
// controller, once per player per frame.
// Entry: game::Player_UpdateAimRay (hooks/reimpl.cpp).
//
// 1. Collects last frame's async raycast (+0x174): the aim point (*out) is
//    its hit (or the point it reached), the hit object the first target
//    candidate, +0x120 the human the hit body belongs to.
// 2. Builds the ray from the player's camera-table slot through the reticle
//    (vertical offset +0x118 at the near plane, scaled by the fov and zoom
//    +0x4f0; or toward the aim lock +0x1b0's target): origin +0x130, unit
//    direction +0x13c, reticle angle +0x154.
// 3. Issues this frame's raycast along it (from Player_AimRayStart's start past the
//    character to 200 m, ignoring the character or the vehicle it rides),
//    runs the screen-space target scan (Player_ScanAimTarget), and keeps the sticky
//    target (+0x15c, +0x160) and the aim target (+0x11c).
//
// VR (weapons::aim_ray: the local player whose body follows the trackers,
// on foot, with a VR slot gun in hand, active = inv +0): step 2's origin and
// direction are the active gun's muzzle and its forward axis
// (Weapon_GetMuzzlePose, Pose_Forward: the shot direction of the
// reimplemented Weapon_UpdateFire). Steps 1 and 3 run as stock on that ray,
// so the aim point, the shot range (Projectile_InitFromSpawn) and +0x120
// follow the barrel. The muzzle is last frame's (this runs before the
// attachment pass), as the raycast result is last frame's anyway. The
// reticle angle +0x154 stays the camera's (the HUD reticle is fixed on
// screen). The target scan is screen-space (the camera's projection), so the
// aim target +0x11c and the sticky (grapple) target stay on the view; only
// its depth gate uses the ray, and the barrel's hit is the candidate when the
// scan finds none.
//
// Other readers of the ray follow it too: next frame's
// ControllerPlayer_UpdateOnFoot faces the character along +0x13c's heading
// while the stance is raised (the posed body keeps agreeing with the view:
// docs/body_placement.md, Facing), Lua Player.GetTargetUnderReticle returns the
// aim point, and the grapple candidate is the sticky target (the scan's
// target, else the barrel's hit).
//
// Deviations: atan2 is the C runtime's (the original calls
// __libm_sse2_atan2; same double-precision function). The ray's ignore
// handle (a pure lookup) is computed before the ray, not after it.
//
// Calls (original): RaycastResult_Init, Raycast_GetResult (thunk),
// FUN_00638610, PoseStore_GetOwnerObject, ComponentStore_Find,
// PhysicsActor_GetKind, PhysicsActor_FindPart (thunk), Raycast_GetHitBodyRecord, FUN_00690c90
// (thunk), Matrix_Copy3x4, __libm_sse2_atan2, PlayerAimLock_GetPoint,
// Vector_Normalize, PoseStore_HandleToSlot, Player_AimRayStart, Raycast_Issue, Player_ScanAimTarget,
// Player_ValidateAimTarget.
// Writes: *out, player +0x11c, +0x120, +0x130, +0x13c, +0x154, +0x15c,
// +0x160, +0x174.
#pragma once

#include <cstdint>

namespace mc2vr::reimpl {

void Player_UpdateAimRay(uint8_t *player, float *aim_point, float dt);

} // namespace mc2vr::reimpl
