// Camera shake off in the HMD (docs/camera_shake.md). Replaces
// CamShake_ApplyToPose at Cam_Update's call (hooks/reimpl.cpp kCallSites):
// every shake source (damage, explosions, weapon fire, CameraShake objects)
// reaches the camera pose only there.
#pragma once

#include "game/camera.hpp"

namespace mc2vr::hooks {

// HMD off: the original. HMD in use: the original on a copy of the pose, so
// the shake state still steps (list entries expire, springs settle) and
// nothing is left to jolt the view when the HMD comes off; the copy is dropped.
void Cam_ApplyShake(game::CamShake *shake, float dt, game::Pose *pose);

} // namespace mc2vr::hooks
