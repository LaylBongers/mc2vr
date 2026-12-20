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
// Method (per frame, solve()): a constraint solve seeded by EgoPoser's
// posture, with the game's bone lengths fixed (the structure of VR body IK
// such as VRIK).
//   1. Seed: global rotations. A mapped game bone b with SMPL joint j gets
//      G[b] = P · R_j · A_b, where R_j is the joint's global rotation in STAGE
//      and A_b = D_b · Gref[b] its rest alignment: Gref[b] is the bone's
//      reference-pose model rotation, D_b the rotation that turns the game's
//      rest segment (b -> its mapped child) onto SMPL's T-pose segment, with
//      model +Z (else +Y) as the twist reference that stays put (init()).
//      At R = I (T-pose) every mapped segment lies along SMPL's; the game's
//      reference pose (arms ~60° down) is recovered when the SMPL arms hang
//      the same way. The head takes the HMD's rotation instead of joint 15's,
//      the wrists the grips' (when tracked). Unmapped bones keep their
//      reference-local rotation: G[b] = G[parent] · ref_q[b]. Positions are
//      FK with the game's bone lengths (reference local translations).
//   2. Spine fit, pelvis to head. The head bone's position is pinned: the eye
//      target minus the eyes' offset from the head bone under the HMD
//      rotation. The Root goes along EgoPoser's head -> pelvis direction, at
//      the distance where the character's own Spine1 -> Head chain, in its
//      seeded posture, spans exactly from Spine1 to the head target. The
//      chain (joints Spine1, Spine2, Chest, Neck) is then solved so the head
//      lands exactly: the smallest change of the joints' local rotations
//      (sum of squares over those four and the head joint, whose local
//      rotation changes as the neck moves under the HMD-fixed head) that
//      reaches the target, by damped Gauss-Newton on that minimum-norm
//      problem. A body already in the character's proportions needs no
//      change, and the bend shears over the chain instead of one joint.
//   3. Legs: two-bone (thigh -> shin -> foot) per side onto the foot target,
//      which the foot planting chooses (vr/foot_plant.cpp, Plant below): a
//      planted foot is locked in the world at the ground (Inputs::ground_y),
//      flat, with EgoPoser's yaw; a swinging one follows EgoPoser's ankle
//      relative to its pelvis (scaled, through P) from the placed Root, lifted
//      by EgoPoser's ankle height above its contact height; a foot the leg
//      can't keep planted steps under the body. The knee flexes about
//      EgoPoser's knee hinge (the knee joint's +x) until the hip–ankle
//      distance is right, then the leg swings onto the target. Out of reach
//      the leg straightens toward the target and the gap stays (foot_error):
//      the head is absolute and the spine keeps EgoPoser's posture.
//   4. Two-bone IK per arm (bicep -> forearm -> hand): the hand onto the grip
//      target (relative to the eye target: eye + P·(wrist − head) in STAGE),
//      the FK elbow (which follows EgoPoser's) as the pole; the hand keeps its
//      target rotation.
//   5. Locals: q = G[parent]⁻¹ · G[b], t = reference translation (bone lengths
//      kept); the Root's translation is locked, so its displacement goes into
//      Bone_Hips' and Bone_Spine1's. Only the Root's subtree is produced;
//      bones outside it (0..2, the attachment helpers 99..115) stay as the
//      animation left them.
// Without a tracked head there is nothing to pin: the seeded posture with the
// Root on its reference spot (the offline posture checks; vr/full_body never
// solves without the HMD).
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
inline constexpr int kEyeL = 36, kEyeR = 37;  // bone_eyeball_left/right (39/40 are the eyebrows)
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
inline constexpr int kJointPelvis = 0, kJointHead = 15;
inline constexpr int kJointKnee[2] = {4, 5}, kJointAnkle[2] = {7, 8};
inline constexpr int kJointWrist[2] = {20, 21}, kJointElbow[2] = {18, 19};

// The chain the spine fit solves: its joints, then the head bone it ends at.
inline constexpr int kSpineJoints = 4;
inline constexpr int kSpineChain[kSpineJoints + 1] = {bone::kSpine1, bone::kSpine2, bone::kChest, bone::kNeck,
                                                      bone::kHead};

// The game skeleton as init() needs it (reference pose, parent-relative).
struct Skeleton {
    int bones = 0;
    const int16_t *parent = nullptr;
    const Vec3 *ref_t = nullptr;
    const Quat *ref_q = nullptr;
};

// SMPL-H rest joints (T-pose, canonical frame, metres) and parents, and the
// grip -> wrist mapping derived from the template's hand (the server's,
// poser_shm::RestSkeleton; docs/egoposer.md "Grip -> wrist").
struct SmplRest {
    int32_t parent[kJoints];
    Vec3 joint[kJoints];
    float sole_y;            // the template's soles (lowest vertex) in the same frame
    Quat grip_rot[2];        // R_wrist = R_grip · grip_rot (left, right)
    Vec3 grip_offset[2];     // the wrist joint from the grip origin, wrist frame, metres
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
    float upper_len[2], lower_len[2];  // arm: bicep -> forearm, forearm -> hand
    float thigh_len[2], shin_len[2];   // leg: thigh -> shin, shin -> foot
    float ankle_h[2];                  // the character's rest ankles (Foot bones) above the ground (model y)
    float smpl_ankle_h[2];             // the template's rest ankles (joints 7/8) above its soles
    Quat grip_rot[2];                  // SmplRest's
    Vec3 grip_offset[2];
};

// False (rig.ok false, reason set) when the skeleton isn't the one mapped.
bool init(const Skeleton &skel, const SmplRest &rest, Rig &rig, const char **reason);

// The wrist joint's pose from a grip pose (the same mapping the server feeds
// EgoPoser): rotation R_grip · C, position p_grip + R_wrist · O.
Quat grip_wrist_rot(const Rig &rig, int side, Quat grip_rot);
Vec3 grip_wrist_pos(const Rig &rig, int side, Quat grip_rot, Vec3 grip_pos);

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
    Vec3 joint_pos[kJoints];  // the body's joint positions, STAGE, player metric (floor y 0)
    Quat placement;           // P: STAGE -> model (a yaw)
    Tracked head;             // HMD (VIEW: the eyes' centroid): its rotation (the position is in eye_target)
    Tracked grip[2];          // grips (left, right), the last valid ones; weighted (Tracked::weight)
    Vec3 hand_origin;         // the head position the grips are taken relative to (STAGE)
    // The eyes' target, model space: the camera is the HMD, so the posed eye
    // midpoint lands here exactly and the body never moves the view.
    Vec3 eye_target;
    // The player -> character scale (the character's eye height / the
    // player's): tracked positions (offsets from the head, the pelvis and the
    // ankles) are scaled by it, so a standing player is at the character's
    // eye height.
    float scale = 1.0f;
    // The ground's height in model space: where the engine grounds the
    // skeleton, i.e. its origin bone (0) as the animation placed it this frame
    // (-0.06 m standing: the character's origin floats above the terrain).
    // The skeleton's rest pose stands on its origin, so foot and eye heights
    // are measured from here.
    float ground_y = 0.0f;
    // The template -> player metric: the server's scale (template eye height
    // / the player's, poser_shm::Body::scale); the template's rest ankle
    // height divided by it is the planted ankle height in the body.
    float template_scale = 1.0f;
    // Model transform of the Root's parent (as the animation left it).
    Quat root_parent_q;
    Vec3 root_parent_t;
    // The character's model -> world transform this frame (planted feet are
    // held in the world, so they stay put when the character or the play
    // space moves).
    Quat world_q;
    Vec3 world_t;
    // Seconds since the previous solve (the planting's blends and steps).
    float dt = 0.0f;
    // EgoPoser's foot motion for the stance (vr/foot_plant.cpp): the newest
    // served body's sample (poser_shm::Body::grid) and its ankles (STAGE,
    // player metric), measured between bodies on the 60 Hz grid. joint_pos
    // above is the body resampled to this frame's display time
    // (vr/body_timing); the stance reads the served bodies themselves.
    int64_t body_grid = 0;
    Vec3 stance_ankle[2];
};

// Foot planting state (vr/foot_plant.cpp), kept across frames per character.
enum class FootMode : uint8_t { kSwing, kPlanted, kStep };
struct FootPlant {
    FootMode mode = FootMode::kSwing;
    Vec3 lock;              // planted: the ankle's place in the world (its height: the ground's)
    Vec3 step_from;         // stepping: where the step started, world
    float step_u = 0.0f;    // stepping: progress 0..1
    Vec3 blend_from;        // model-space offset of the target at the last swing/plant change, fading
    float blend_u = 1.0f;   // 1 = blended in
    float flat = 0.0f;      // the foot's rotation: 0 EgoPoser's, 1 flat on the ground with EgoPoser's yaw
    Vec3 target;            // the last target, model space
    bool settled = false;   // planted and blended in, last frame (the slide is measured from there)
    Vec3 ankle_world;       // the posed ankle last frame, world
    // EgoPoser's foot (STAGE, player metres), updated per body.
    Vec3 ego_prev;
    float speed = 0.0f;     // horizontal ankle speed, smoothed, m/s
    float lift = 0.0f;      // ankle height above the contact height, m
};
struct Plant {
    bool started = false;   // a body was observed
    int64_t grid = 0;       // the last observed body
    // EgoPoser's contact height: a running estimate of its lower foot's
    // height (the ankle above the template's rest ankle height, player
    // metres). EgoPoser's absolute foot heights are biased (3-9 cm above its
    // floor), so lifts are measured from here, not from the floor.
    float contact = 0.0f;
    FootPlant foot[2];
    void reset() { *this = Plant{}; }
};

struct Output {
    Quat local_q[kMaxBones];  // valid for rig.in_root bones
    Vec3 local_t[kMaxBones];
    Vec3 eye;                 // the posed eye midpoint, model space
    float eye_error = 0;      // |posed eye − eye target|, m (~0; 0 without a tracked head)
    // |Root − EgoPoser's pelvis|, m: its pelvis relative to its head joint
    // (scaled, through P) hung from the posed head bone. What the character's
    // proportions moved the pelvis by.
    float pelvis_offset = 0;
    // The spine fit's change of each local rotation from the seed, degrees:
    // Spine1, Spine2, Chest, Neck, Head (kSpineChain).
    float spine_bend_deg[kSpineJoints + 1] = {};
    Vec3 foot_target[2];      // the ankle (Foot bone) targets, model space
    float foot_error[2] = {}; // |ankle − foot target| after the leg IK, m (0 without a tracked head)
    bool foot_reach[2] = {};  // the target was within the leg's reach
    float hand_error[2] = {}; // |hand − grip target| after IK, m (0 when no IK)
    bool ik[2] = {};
    // Planting (0 without a tracked head): the feet's modes after this frame,
    // a planted foot's horizontal slide in the world since the last frame
    // (planted and blended in on both; 0 by construction while reachable),
    // steps begun this frame (out of reach or past the stride).
    FootMode foot_mode[2] = {};
    float slide[2] = {};
    bool stepped[2] = {};
    float contact = 0;        // Plant::contact
};

// plant: the planting state of this character (reset it for a new character
// or after a pause; a fresh state plants the feet EgoPoser has on the floor
// where they are).
void solve(const Rig &rig, const Inputs &in, Plant &plant, Output &out);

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
