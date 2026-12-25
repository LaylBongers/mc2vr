// The full-body pose writer's engine object: our own bone controller
// (docs/reverse_engineering/character_pose.md "Bone controllers"), with a
// hand-built vtable (game/animation.hpp bone_controller), attached through
// BoneControllerRuntime_AddController at priority 20 (after the stock
// procedural controllers at 10, before BodyBoneTracker at 25:
// docs/reverse_engineering/skeleton.md). No hook: the engine calls it.
//
// This file is the game-ABI half: the object, its slots, attach/detach and
// the hkaPose decode. What to write is vr/full_body's (on_pose).
//
// Lifetime. One controller at a time, on one character. attach() to another
// handle marks the old one stale: its IsDone returns true and the engine
// deletes it (slot 0) at its next update. The engine also deletes it when
// the character's runtime goes (death, despawn); the destructor clears ours.
// The handle is kept apart from the object, so nothing dereferences a
// controller the engine may have freed.
#pragma once

#include <cstdint>

#include "game/animation.hpp"

namespace mc2vr::hooks::body_controller {

inline constexpr int32_t kPriority = 20;
inline constexpr uint32_t kTypeHash = 0x4d434250u;  // "MCBP"; no game type uses it

// The pose as OnPose hands it (AnimSystem_PoseTask's stack hkaPose), decoded.
struct PoseView {
    int bones = 0;
    const int16_t *parent = nullptr;          // skeleton parentIndices
    const game::QsTransform *ref = nullptr;   // skeleton reference pose (local)
    const uint8_t *const *bone = nullptr;     // skeleton hkaBone*[] (names: game::hka_bone)
    game::QsTransform *local = nullptr;       // pose locals
    const game::QsTransform *model = nullptr; // pose model space (valid where not model-dirty)
    uint32_t *flags = nullptr;                // pose flags
    uint8_t *model_in_sync = nullptr;
    const void *skeleton = nullptr;           // identity of the skeleton (cache key)
};

// Update thread. Attaches a controller to `handle` (the old one, if any,
// goes stale). False = the add failed (no animated model yet); retried by the
// caller after a back-off.
bool attach(uint32_t handle);
// Marks the current controller stale (the engine deletes it).
void detach();
// The handle the live controller is on, 0 = none.
uint32_t attached_handle();
// hooks::frame_count() of the live controller's last OnPose (0 = never).
uint64_t last_pose_frame();

} // namespace mc2vr::hooks::body_controller
