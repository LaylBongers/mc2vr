// AiTrack_SetPose (0x0058b770) — reimplementation.
//
// STATUS: transcribed (2026-12-24) from the disassembly; not live-verified yet.
// Ghidra plate: AiTrack_SetPose. Notes: docs/reverse_engineering/ai_aim.md.
// Original: ECX = track, EAX = sample (a Pose); plain ret. From AiTrack_RefreshTarget.
// Entry: game::AiTrack_SetPose (hooks/reimpl.cpp).
//
// An AI's track of a target takes the target's pose: position and rotation
// copied, the serial one past the larger of the two. For a human target
// (flags: bit 0 clear, bits 1-4 == 2) with an action graph, the position is
// raised to its aim point: the feet + g_AiTrackAimHeight[the action state's
// row] (1.6 m, 1.0 m crouched, 0.3 m swimming), and the serial bumped again.
// Then, when latched (+0x74), the offset +0x68 rotated by the pose is added.
//
// VR: for the VR player as the target, the aim height follows the head
// (vr/crouch.hpp aim_height: the eye height in character space − 0.108 m,
// which is the stock 1.6 m standing), instead of the action state's row.
//
// Calls (original): Relation_GetRecordOrDefault (inlined in the original),
// Pose_RotateVector.
#pragma once

#include <cstdint>

#include "game/camera.hpp"

namespace mc2vr::reimpl {

void AiTrack_SetPose(uint8_t *track, const game::Pose *sample);

}  // namespace mc2vr::reimpl
