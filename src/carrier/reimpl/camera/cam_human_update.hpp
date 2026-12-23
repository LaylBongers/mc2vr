// CamHuman_Update (0x0071dd80) — reimplementation.
//
// STATUS: transcribed (2026-12-20), statically checked against the disassembly;
// not live-verified yet.
// Ghidra plate: CamHuman_Update. Notes: docs/first_person_camera.md,
// docs/reverse_engineering/camera_classes.md.
// Original: thiscall(camera, dt), ret 4; CamHuman_vtbl slot 4, once per game
// frame for the on-foot camera (update thread, inside CameraTable_FillLoop).
// Entry: game::CamHuman_Update (hooks/reimpl.cpp).
//
// The on-foot orbit camera. With the target character's pose and physics
// actor: steps the aim-mode timers, the smoothed offset block (+0x9d8), the
// look input into yaw (+0x618) / normalized pitch (+0x61c), with the aim-mode
// turn toward the actor's aim target; then builds the camera matrix: the pivot
// (character pose * Bezier over pitch, rotated by yaw) and the look-at point
// (second Bezier) give the heading and pitch angles of RotationX * RotationY,
// at the pivot plus a decaying offset (+0x700), the height smoothed
// (FUN_0070d5c0), with the aim sway. The matrix becomes the working pose
// (+0x24 pos / +0x34 quat, serial bumped), then Cam_Update.
//
// VR: in first person, first_person::on_human_camera_matrix rewrites the
// matrix's position (the eye point) where it's final, before the working
// pose (docs/first_person_camera.md). In first person CamHuman_ComputeLookDeltas gets
// no lock target (0, its stock untargeted input), so the look assist (aim
// friction, turn-acceleration damping, yaw pull) is off. The first-person view
// cancels the switch blend (+0x514) as CamCar_Update's in-car view does, so a
// camera swap into it (a vehicle exit) cuts instead of easing in over 2 s.
//
// Calls (original): PoseStore_GetPoseByHandle, ComponentStore_Find,
// PhysicsActor_GetKind, CamHuman_FindLockTarget, FUN_0071c1d0, FUN_0071c360,
// FUN_0071bf70, FUN_0071af30, CamHuman_ComputeLookDeltas, FUN_0071d1e0,
// Angle_LerpWrapped, FUN_0071bc30, Float_Floor, Float_Sqrt, D3DX (quaternion
// normalize, rotation quaternion/X/Y, transform normal, multiply),
// FUN_0070cda0 x2, FUN_0070d5c0, CamHuman_ApplyAimSway, FUN_00823400,
// Cam_Update.
// Writes: the camera object; the global at 0x00dfcddc (scaled while the actor
// is set).
//
// Deviations: atan2 is the C runtime's instead of __libm_sse2_atan2 (double
// in, rounded to float after, so the result differs only if the two disagree
// across a float rounding boundary). The x87 blocks (the yaw wrap, the aim
// pitch with fpatan) are long double math, which rounds under the thread's x87
// precision control exactly as the original's x87 code does.
#pragma once

#include "game/camera.hpp"

namespace mc2vr::reimpl {

void CamHuman_Update(game::CamHuman *self, float dt);

} // namespace mc2vr::reimpl
