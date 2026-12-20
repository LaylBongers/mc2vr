// The network's output -> the body (docs/egoposer.md "Outputs";
// docs/poser_server.md "Body"): 6D decoded with Gram-Schmidt, forward
// kinematics over the baked rest skeleton with the pelvis at the origin, the
// body translated so joint 15 sits on the tracked head joint, then back to
// STAGE space with the scale undone. Mirrored by tools/egoposer_features.py
// body().
#pragma once

#include "common/poser_shm.hpp"
#include "poser/features.hpp"
#include "poser/files.hpp"
#include "poser/mat3.hpp"

namespace mc2vr::poser {

struct BodyPose {
    M3 global[22];  // STAGE, joint axes SMPL-canonical (W^T R_A)
    M3 local[22];   // parent-relative (joint 0: global in the AMASS world)
    V3 pos[22];     // STAGE, unscaled
};

M3 decode6d(const float v[6]);

void solve_body(const Rest &rest, const float root[6], const float pose[126], const Window &win, BodyPose &out);

// Into the shared-memory record (quaternions xyzw). raw_pelvis: the pelvis's
// global rotation (STAGE) from the network's output before the temporal
// filter (poser_shm::Body::raw_pelvis_rot).
void to_shm(const BodyPose &b, const M3 &raw_pelvis, const Window &win, uint32_t seq, poser_shm::Body &out);

// The angle between two rotations, radians.
double rotation_angle(const M3 &a, const M3 &b);

} // namespace mc2vr::poser
