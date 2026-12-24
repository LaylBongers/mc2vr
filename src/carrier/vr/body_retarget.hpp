// Retargeting the EgoPoser body (22 SMPL-H joints, STAGE) onto the game's
// player skeleton (docs/body_retarget.md, docs/body_placement.md,
// docs/reverse_engineering/skeleton.md). Plain math: no game, OpenXR or
// Windows dependency.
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
//   (Seated: the Root is pinned to the seat animation's pelvis instead, and
//   the spine fit alone reaches for the head; Inputs::Seated.)
//   3. Legs: procedural (vr/foot_plant.cpp, Plant below; seated: as animated); EgoPoser's legs
//      don't enter, except its knee swivel as a weak hint for which way the
//      knees point. A planted foot is locked in the world on the ground
//      (Inputs::ground_y), flat, at its locked yaw; a foot too far from its
//      rest spot under the pelvis (led by the pelvis's velocity), turned too
//      far from the pelvis, or out of reach steps there in an arc. The legs
//      are seeded from the reference pose: the thigh and shin turned to the
//      knee yaw (halfway between the pelvis's and the foot's, pulled toward
//      EgoPoser's knee by kKneeHint), the foot to its yaw. The knee flexes
//      about that yaw's hinge (+X turned) until the hip–ankle distance is
//      right, then the leg swings onto the target. Out of reach the leg
//      straightens toward the target and the gap stays (foot_error): the head
//      is absolute and the spine keeps EgoPoser's posture.
//   4. Two-bone IK per arm (bicep -> forearm -> hand): the hand onto the grip
//      target (relative to the eye target: eye + P·(wrist − head) in STAGE),
//      EgoPoser's elbow swivel carried onto our shoulder -> target axis as the
//      pole (after the collars: each clavicle placed by EgoPoser's shoulder
//      displacement); the hand keeps its target rotation. A two-handed grip (TwoHand) overrides both hands'
//      targets first: the main hand's rotation aims the gun (its palm frame)
//      through the grab point at the support hand, and the support hand is
//      pinned to the grab point on the gun.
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
// The palm helpers (children of the hands): the hand hardpoints a held gun's
// grip sits on, gun frame == palm frame (weapon_attachment.md).
inline constexpr int kPalm[2] = {61, 83};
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
inline constexpr int kJointChest = 9, kJointCollar[2] = {13, 14}, kJointShoulder[2] = {16, 17};
inline constexpr int kJointHip[2] = {1, 2};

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
    float eye_height = 0;    // the template's eyes above its soles, metres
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
    Quat grip_rot[2];                  // SmplRest's
    Vec3 grip_offset[2];
    // The collars (solve() step 3b): the template's rest collar -> shoulder
    // joint vector per side (canonical frame, template metres) and the
    // template -> character body scale (the character's rest eye height
    // over the template's).
    Vec3 smpl_collar_to_shoulder[2];
    float smpl_to_char = 1.0f;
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

// A two-handed grip (docs/body_two_hand.md; the grip itself is
// vr/weapons'): one hand holds a gun (on its palm helper, gun frame == palm
// frame), the other grips it at a point on its barrel. Pose only.
//   - The main hand's rotation is chosen so the gun, turning about its grip
//     (the main palm, where the main grip alone puts it), has the grab point
//     on the line from the grip to the support hand's tracked palm (its palm
//     helper as its grip alone would put it, not the pinned bone), and the
//     gun's up as close to the main grip's as that allows (two_hand_aim).
//   - The support hand is pinned to the grab point on the gun as posed (after
//     the main arm's IK), rotated by support_palm_in_gun (palm under the
//     barrel).
// weight blends both in (the caller's ramp): 0 = off.
struct TwoHand {
    float weight = 0.0f;
    int main = 1;   // the hand holding the gun (0 left, 1 right); the other supports
    Vec3 grab;      // the grab point in the gun frame (weapon space, metres; not scaled)
};

// The gun frame for a two-handed grip: the rotation R (model space) with
// R·grab along dir and R's up (+Y) as close to the up of `gun` (the gun frame
// as the main hand alone holds it) as the plane across R·grab allows. R ==
// gun when dir already runs along gun·grab. Falls back to gun when grab or
// dir is degenerate or the up has no component across dir.
Quat two_hand_aim(Quat gun, Vec3 grab, Vec3 dir);
// The support hand's palm frame (its palm helper, bone 61 / 83) in the gun
// frame: palm up under the barrel, the forearm reaching forward and across
// (kSupportYawDeg off the barrel). side: the support hand (0 left, 1 right);
// the right one is the left's mirror image (S·L·S, S = diag(-1, 1, 1)), as the
// palm helpers are (weapon_attachment.md).
Quat support_palm_in_gun(int side);
inline constexpr float kSupportYawDeg = 35.0f;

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
    // Model transform of the Root's parent (as the animation left it).
    Quat root_parent_q;
    Vec3 root_parent_t;
    // The character's model -> world transform this frame (planted feet are
    // held in the world, so they stay put when the character or the play
    // space moves).
    Quat world_q;
    Vec3 world_t;
    // Seconds since the previous solve (the steps and the velocity).
    float dt = 0.0f;
    // A two-handed grip (weight 0: none). Applied only while both grips are
    // valid with weight > 0.
    TwoHand two_hand;
    // Seated (a vehicle seat, docs/vehicle_first_person.md "Seated body"):
    // the pelvis and legs are the seat animation's, the upper body is solved
    // onto the head and grips from there.
    //   - the Root, Bone_Hips and the legs keep the animation's model
    //     rotations (anim_q), the Root its animated position (root_t);
    //   - step 2 pins the Root there instead of hanging it from the head; the
    //     spine fit reaches for the head target from it (out of reach, as close
    //     as the chain gets: eye_error);
    //   - no stepping (step 3): the legs stay as animated.
    // A hand pinned to a point (a held vehicle control: the steering wheel's
    // rim): its palm helper goes there (model space), the hand keeps its
    // target rotation; weight blends it in.
    struct HandPin {
        float weight = 0.0f;
        Vec3 palm;
    } hand_pin[2];
    struct Seated {
        bool on = false;
        const Quat *anim_q = nullptr;  // model rotations as animated, per bone (kMaxBones)
        Vec3 root_t;                   // the Root's effective model position (Bone_Hips' animated
                                       // place minus its reference offset; the Root's own translation is locked)
    } seated;
};

// Stepping state (vr/foot_plant.cpp), kept across frames per character.
enum class FootMode : uint8_t { kPlanted, kStep };
// Why a step began: too far from its spot, turned too far from the pelvis,
// out of the leg's reach (even with the heel lifted, foot_plant's toe-off),
// or the gait cycle's lift-off.
enum class StepWhy : uint8_t { kNone, kDistance, kTurn, kReach, kGait };
struct FootPlant {
    FootMode mode = FootMode::kPlanted;
    Vec3 lock;              // planted: the ankle's place in the world (its height: the ground's)
    float lock_yaw = 0;     // planted: the foot's yaw in the world (radians, away from the reference pose)
    // Planted: the heel's lift (toe-off), radians: the foot pivots about its
    // toe so the leg keeps reaching it as the body moves past.
    float pitch = 0;
    Vec3 step_from;         // stepping: where the step started, world
    float step_from_yaw = 0;
    float step_from_lift = 0;   // stepping: the ankle's height above the ground at the start (toe-off)
    float step_from_pitch = 0;  // stepping: the heel's lift at the start
    float step_u = 0.0f;    // stepping: progress 0..1
    float step_s = 0.0f;    // stepping: its duration, s
    float step_arc = 0.0f;  // stepping: the ankle's peak lift, m
    bool phase_driven = false;  // stepping: a gait-cycle swing (its progress is the cycle's phase)
    float strike = 0.0f;        // stepping: the landing contact's roll, -1 heel first (forward) .. +1 forefoot first
    Vec3 target;            // the last target, model space
    bool settled = false;   // planted last frame (the slide is measured from there)
    Vec3 ankle_world;       // the posed ankle last frame, world
};
struct Plant {
    bool started = false;   // the feet are placed
    Vec3 root_world;        // the Root last frame, world (the velocity)
    Vec3 velocity;          // the Root's horizontal world velocity, smoothed, m/s
    float drop = 0;         // the pelvis drop applied last frame, m (eased: body_retarget::solve)
    // The gait cycle (foot_plant: moving faster than a walk's start): on, its
    // phase (0..1; the left foot at it, the right half a cycle on) and its
    // frequency (Hz, smoothed).
    bool gait = false;
    float phase = 0;
    float cycle_hz = 0;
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
    Vec3 hand[2];             // the posed hand bones after the arms, model space (the alignment check)
    // The elbows' swivel (the elbow's turn about the shoulder -> wrist axis
    // from its reference, degrees, positive outward, away from the body's
    // midline), in EgoPoser's own arm and as posed (0 when no IK), whether
    // the pole came from EgoPoser's swivel (else its arm was about straight),
    // and EgoPoser's own knee swivel (0 when its leg is about straight).
    float swivel_ego_deg[2] = {}, swivel_posed_deg[2] = {};
    float knee_swivel_ego_deg[2] = {};
    bool swivel_from_ego[2] = {};
    bool ik[2] = {};
    // Stepping (0 without a tracked head): the feet's modes after this frame,
    // a planted foot's horizontal slide in the world since the last frame
    // (0 by construction while reachable), why a step began this frame, the
    // pelvis's horizontal world speed (m/s, smoothed), and each knee's yaw
    // away from its default from EgoPoser's hint (degrees).
    FootMode foot_mode[2] = {};
    float slide[2] = {};
    StepWhy step_why[2] = {};
    float pelvis_speed = 0;
    float knee_hint_deg[2] = {};
    // The legs' reach (0 without a tracked head): the ground spot under each
    // hip beyond the leg's reach (m, > 0: the straight leg can't reach the
    // ground there); the pelvis drop the planted feet wanted, the drop
    // applied (m), and whether the straight-spine cap limited it.
    float leg_gap[2] = {};
    // The gait cycle: on this frame, its frequency (Hz) and duty factor (the
    // share of a cycle each foot stands); a landing kept from crossing the
    // other foot.
    bool gait = false;
    float cycle_hz = 0, duty = 0;
    bool crossing_fixed[2] = {};
    float drop_wanted = 0, drop_applied = 0;
    bool drop_capped = false;
    // The two-handed grip (0 when not applied): whether it was applied, the
    // main hand's palm rotation away from its single-hand one (deg, before
    // the blend: the aim correction), and how far the support hand's pin (the
    // grab point on the posed gun) is from its tracked palm (m, character).
    bool two_hand = false;
    float two_hand_correction_deg = 0;
    float support_pull = 0;
};

// What the solve takes from EgoPoser's body (docs/body_ego_features.md),
// computed once per frame from Inputs (the body
// resampled to this frame's display time). The trackers pin the head and the
// hands and the stepper places the feet; where nothing pins the body, the
// solve takes these, each in a form that doesn't depend on how either
// skeleton is built, except the seed rotations.
struct EgoFeatures {
    // The joints' global rotations in model axes (P · R_j). The seed only:
    // the spine and neck (rest-relative, then the spine fit lands the head),
    // the arms' twist about their segments (the IK sets their directions).
    Quat rot[kJoints];
    // The pelvis: its yaw (model, radians, the body's facing for the solve)
    // and the head joint -> pelvis direction (model, unit) and distance
    // (player metres).
    float pelvis_yaw = 0;
    Vec3 pelvis_dir;
    float pelvis_dist = 0;
    // The collars: each shoulder joint's displacement from its rest under the
    // chest (canonical chest axes, character metres).
    Vec3 collar_disp[2];
    // The swivels of the two-bone limbs (radians, about the root -> end axis
    // from the limb's reference; see swivel_frame): the elbows (shoulder,
    // elbow, wrist; reference down tilted back) and the knees (hip, knee,
    // ankle; reference the body's forward). Not ok when the middle joint is
    // within kSwivelMinOffset of the axis (a straight limb has no swivel).
    bool elbow_ok[2] = {}, knee_ok[2] = {};
    float elbow[2] = {}, knee[2] = {};
    // The same, reported positive outward (away from the midline), degrees.
    float elbow_out_deg[2] = {}, knee_out_deg[2] = {};
};
EgoFeatures ego_features(const Rig &rig, const Inputs &in);

// plant: the stepping state of this character (reset it for a new character
// or after a pause; a fresh state plants the feet at their rest spots).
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
