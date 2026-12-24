// HumanPhysics_FrameStep (0x00429be0) — reimplementation.
//
// STATUS: transcribed (2026-12-24) from the disassembly; not live-verified yet.
// Ghidra plate: HumanPhysics_FrameStep. Notes: docs/reverse_engineering/
// human_physics.md "Frame step", docs/room_scale.md.
// Original: cdecl(dt); one call site, InGameShellState_FramePipeline
// 0x004c984c, before the animation update and the camera-table fill.
// Entry: game::HumanPhysics_FrameStep (hooks/reimpl.cpp).
//
// Steps every human physics actor: the full-rate flags; the pre-step over all
// actors (sets up each stepped actor's per-frame owner); up to 5 passes of
// Havok's remaining-time iteration (a batch job, the integrate, a batch job,
// the cast results, then the publish pass, which ends the loop once no
// owner has time left); the post-step. Each functor run holds the hkpWorld's
// critical-operations lock and runs its pending operations on the last unlock.
//
// VR: the room-scale placement's observation points (vr/room_scale.hpp) for
// the VR player's actor: after the pre-step, after the passes, after the
// post-step. Stock behaviour otherwise.
//
// Calls (original): HumanPhysics_UpdateFullRateFlags, thunk_FUN_02562400,
// HumanPhysics_ForEachActor, HumanPhysics_BatchPass, HumanPhysics_PublishPass,
// thunk_FUN_02534210 (pending operations), FUN_0084af20.
// Writes: DAT_0117405c, DAT_01174060, DAT_01174064 (cleared after
// FUN_0084af20); the world's lock count (+0x84).
#pragma once

namespace mc2vr::reimpl {

void HumanPhysics_FrameStep(float dt);

}  // namespace mc2vr::reimpl
