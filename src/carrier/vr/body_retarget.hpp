// Retargeting the EgoPoser body (22 SMPL-H joints, STAGE) onto the game's
// player skeleton (docs/full_body.md "Retargeting",
// docs/reverse_engineering/skeleton.md). Plain math: no game, OpenXR or
// Windows dependency, so tools/test/test_body_retarget.cpp runs it offline.
//
// Frames. SMPL's canonical joint frame (+x body left, +y up, +z forward) and
// the game's model space (+X the character's left, +Y up, +Z forward, origin
// at the feet) have the same axes, so a body in its rest T-pose with identity
// global rotations is already "in model space". STAGE (OpenXR: +X right, +Y
// up, -Z forward) reaches model space through the placement yaw P (a rotation
// about +Y; for a player facing STAGE -Z that is the 180° turn), which the
// caller chooses (vr/full_body.cpp).
//
// Method (per frame, solve()):
//   1. Global rotations. A mapped game bone b with SMPL joint j gets
//      G[b] = P · R_j · A_b, where R_j is the joint's global rotation in STAGE
//      and A_b = D_b · Gref[b] its rest alignment: Gref[b] is the bone's
//      reference-pose model rotation, D_b the rotation that turns the game's
//      rest segment (b -> its mapped child) onto SMPL's T-pose segment, with
//      model +Z (else +Y) as the twist reference that stays put (init()).
//      At R = I (T-pose) every mapped segment lies along SMPL's; the game's
//      reference pose (arms ~60° down) is recovered when the SMPL arms hang
//      the same way. The head takes the HMD's rotation instead of joint 15's,
//      the wrists the grips' (when tracked). Unmapped bones keep their
//      reference-local rotation: G[b] = G[parent] · ref_q[b].
//   2. FK with the game's bone lengths (reference local translations).
//   3. Placement: the Root at the reference Root's horizontal position, at
//      the height that puts the eye midpoint (bones 39/40) at the HMD height
//      above the floor (STAGE y; STAGE floor = model y 0).
//   4. Two-bone IK per arm (bicep -> forearm -> hand): the hand onto the grip
//      target (relative to the posed eye: eye + P·(wrist − head) in STAGE), the
//      FK elbow (which follows EgoPoser's) as the pole; the hand keeps its
//      target rotation.
//   5. Locals: q = G[parent]⁻¹ · G[b], t = reference translation (bone lengths
//      kept), except the Root's, which carries the placement. Only the Root's
//      subtree is produced; bones outside it (0..2, the attachment helpers
//      99..115) stay as the animation left them.
#pragma once

#include <cstdint>

#include "vr/vec_math.hpp"

namespace mc2vr::body_retarget {

using math::Quat;
using math::Vec3;

inline constexpr int kJoints = 22;
inline constexpr int kMaxBones = 160;

// The player skeleton's bones the retarget uses (live dump 2026-12-20,
// skeleton.md); init() checks the hierarchy against them.
namespace bone {
inline constexpr int kRoot = 3, kHips = 4, kSpine1 = 17, kSpine2 = 18, kChest = 20, kNeck = 25, kHead = 26;
inline constexpr int kEyeL = 39, kEyeR = 40;
inline constexpr int kThigh[2] = {9, 13}, kShin[2] = {10, 14}, kFoot[2] = {11, 15}, kToe[2] = {12, 16};
inline constexpr int kShoulder[2] = {55, 77}, kBicep[2] = {57, 79}, kForearm[2] = {58, 80}, kHand[2] = {60, 82};
inline constexpr int kMiddle1[2] = {65, 87};
inline constexpr int kCount = 116;
}  // namespace bone

// SMPL-H joint -> game bone (skeleton.md "SMPL-H 22-joint map"). [0] = left.
inline constexpr int kJointToBone[kJoints] = {
    bone::kRoot,                                    // 0 pelvis
    9, 13,                                          // 1/2 hips
    bone::kSpine1,                                  // 3 spine1
    10, 14,                                         // 4/5 knees
    bone::kSpine2,                                  // 6 spine2
    11, 15,                                         // 7/8 ankles
    bone::kChest,                                   // 9 spine3
    12, 16,                                         // 10/11 feet
    bone::kNeck,                                    // 12 neck
    55, 77,                                         // 13/14 collars
    bone::kHead,                                    // 15 head
    57, 79,                                         // 16/17 shoulders
    58, 80,                                         // 18/19 elbows
    60, 82,                                         // 20/21 wrists
};
inline constexpr int kJointHead = 15, kJointWrist[2] = {20, 21}, kJointElbow[2] = {18, 19};

// The game skeleton as init() needs it (reference pose, parent-relative).
struct Skeleton {
    int bones = 0;
    const int16_t *parent = nullptr;
    const Vec3 *ref_t = nullptr;
    const Quat *ref_q = nullptr;
};

// SMPL-H rest joints (T-pose, canonical frame, metres) and parents.
struct SmplRest {
    int32_t parent[kJoints];
    Vec3 joint[kJoints];
};

// Precomputed per skeleton pair (init()).
struct Rig {
    bool ok = false;
    int bones = 0;
    int16_t parent[kMaxBones];
    Vec3 ref_t[kMaxBones];
    Quat ref_q[kMaxBones];
    Quat ref_model_q[kMaxBones];  // Gref
    Vec3 ref_model_t[kMaxBones];
    bool in_root[kMaxBones];      // the Root's subtree (Root included): what solve() writes
    int joint_of[kMaxBones];      // SMPL joint driving the bone, -1 = unmapped
    Quat align[kJoints];          // A_j = D_j · Gref[bone(j)]
    float align_deg[kJoints];     // |D_j| in degrees (diagnostics)
    float upper_len[2], lower_len[2];
};

// False (rig.ok false, reason set) when the skeleton isn't the one mapped.
bool init(const Skeleton &skel, const SmplRest &rest, Rig &rig, const char **reason);

// Grip -> SMPL wrist frame and the wrist joint's offset from the grip centre
// in that frame; twins of src/poser/features.hpp kGripToWrist /
// kGripToWristOffset (keep them equal; OPEN: calibrate, docs/egoposer.md).
Quat grip_to_wrist(int side);
Vec3 grip_to_wrist_offset(int side);

// OpenXR view orientation (x right, y up, -z forward) -> SMPL head frame
// (x left, y up, z forward): q · Ry(π).
Quat view_to_head(Quat view);

struct Tracked {
    bool valid = false;
    Quat rot;  // STAGE
    Vec3 pos;  // STAGE
    // Grips: how much this pose drives the hand (poser_shm::Body::hand_tracked;
    // 1 = pinned, 0 = EgoPoser's relaxed arm). The head ignores it.
    float weight = 1.0f;
};

struct Inputs {
    Quat joint_rot[kJoints];  // the body's global rotations, STAGE (canonical joint axes)
    Vec3 pelvis_pos;          // the body's pelvis, STAGE (for the eye-error diagnostic)
    Quat placement;           // P: STAGE -> model (a yaw)
    Tracked head;             // HMD (VIEW: the eyes' centroid): rotation and height
    Tracked grip[2];          // grips (left, right), the last valid ones; weighted (Tracked::weight)
    Vec3 hand_origin;         // the head position the grips are taken relative to (STAGE)
    // The eyes' horizontal target, model space (x, z; y unused: the height is
    // the HMD's). The camera is the HMD: the Root is moved so the posed eyes
    // land here, so the body follows the head and never moves the view.
    Vec3 eye_target;
    // Model transform of the Root's parent (as the animation left it).
    Quat root_parent_q;
    Vec3 root_parent_t;
};

struct Output {
    Quat local_q[kMaxBones];  // valid for rig.in_root bones
    Vec3 local_t[kMaxBones];
    Vec3 eye;                 // the posed eye midpoint, model space
    float body_offset = 0;    // horizontal distance of the Root from its reference spot, m (the body under the head)
    float hand_error[2] = {}; // |hand − grip target| after IK, m (0 when no IK)
    bool ik[2] = {};
};

void solve(const Rig &rig, const Inputs &in, Output &out);

// Two-bone IK: shoulder s, elbow e, hand h (current positions), target t,
// pole p (a point on the side the elbow should bend toward). Returns the new
// elbow; *reached = the clamped target the hand ends at. The lengths are
// |e − s| and |h − e|.
Vec3 two_bone_ik(Vec3 s, Vec3 e, Vec3 h, Vec3 t, Vec3 p, Vec3 *reached);

// The yaw (rotation about +Y) part of q: the yaw that moves +Z where q moves
// it, projected on the floor. Identity when q points +Z straight up/down.
Quat yaw_of(Quat q);

// The yaw taking horizontal direction v (its y ignored) onto model +Z.
Quat yaw_onto_z(Vec3 v);

} // namespace mc2vr::body_retarget
