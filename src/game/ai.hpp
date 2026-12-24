// AI target tracks: where NPCs aim at a target (docs/reverse_engineering/
// ai_aim.md).
#pragma once

#include <cstddef>
#include <cstdint>

#include "game/camera.hpp"
#include "game/function.hpp"
#include "game/global.hpp"

namespace mc2vr::game {

// An AI's track of a target object (the fields AiTrack_SetPose touches).
namespace ai_track {
inline constexpr uintptr_t kFlags = 0x00;         // u32: bit 0 set = not an object; bits 1-4 == 2 = a human
inline constexpr uintptr_t kPose = 0x08;          // Pose: the target's pose, raised to its aim point
inline constexpr uintptr_t kHandle = 0x44;        // u32: the target's handle
inline constexpr uintptr_t kOffset = 0x68;        // vec3: an offset in the target's frame (latched once)
inline constexpr uintptr_t kHasOffset = 0x74;     // u8
}  // namespace ai_track

// The aim height above a human target's feet, by its action state: [0] 1.6 m
// (any other state), [1] 1.0 m (the crouch states 0xc8886020, 0x403991e8),
// [2] 0.3 m (swimming 0x614db965, and 0xfc8d859d).
using g_AiTrackAimHeight = GlobalArray<float, 0x00dfccb8u, 3>;
namespace ai_state {
inline constexpr uint32_t kCrouchA = 0xc8886020u, kCrouchB = 0x403991e8u;
inline constexpr uint32_t kSwim = 0x614db965u, kLow = 0xfc8d859du;
}  // namespace ai_state

// Sets the track's pose from a sample (the target's pose): ECX = track, EAX =
// sample; plain ret. Reimplemented: reimpl/ai/track_pose.hpp.
inline constexpr Function<void(uint8_t *track, const Pose *sample)> AiTrack_SetPose{
    "AiTrack_SetPose", 0x0058b770u, {ECX, EAX}};

}  // namespace mc2vr::game
