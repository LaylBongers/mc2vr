// debug_skeleton_dump=on: logs the player character's skeleton once in
// gameplay ("skel:" lines; docs/reverse_engineering/skeleton.md), for the
// full-body retarget (docs/full_body.md).
//
// The bone names and the reference pose live only in the loaded asset, so
// this reads them live. Mechanism: a one-shot engine bone controller (the
// hand-built vtable layout of game/animation.hpp, no hook), attached through
// BoneControllerRuntime_AddController to the on-foot camera's target. Its
// OnPose gets the pose and the skeleton name map and logs:
//   - the controller list of the character (vtable, priority = node key);
//   - the skeleton: name, counts, name-map capacity/entries;
//   - per bone: index, parent, name, the name hash (hka_bone_name_hash: the hex name parsed) and whether the
//     name map resolves it back to the index, lockTranslation, the reference
//     pose (local T/Q/S), the reference model-space translation (composed
//     here), the current local T/Q (the animated pose as earlier controllers
//     left it) and the flag word;
//   - the character's pose-store position/quaternion (world).
// It then reports IsDone and the engine deletes it. Once per character
// (at most 4). Read-only: the pose is not modified.
#pragma once

#include <cstdint>

namespace mc2vr::skeleton_dump {

// mc2vr.conf debug_skeleton_dump=on|off (default off). False on bad input.
bool set_enabled(const char *value);

// Debug tap: the on-foot camera's target character (CamHuman_Update, update
// thread, every update). Attaches the dump controller once per character.
void observe_target(uint32_t handle);

} // namespace mc2vr::skeleton_dump
