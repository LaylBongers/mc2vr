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
//      rotation. The Root goes along EgoPoser's head -> pelvis direction, to
//      the height EgoPoser's leg posture gives the character's legs (its
//      pelvis height over its standing one, applied to the character's
//      straight-legged hip height): from where the character's own Spine1 ->
//      Head chain, in its seeded posture, spans to the head target, the hip
//      moves along that line; a raise (the chain shortened) only as far as
//      the spine takes it (soft cap kSpineAbsorb; the rest bends the knees),
//      a drop no farther than the chain straight. The feet don't move it:
//      they are planned at that height (step 3).
//      The chain (joints Spine1, Spine2, Chest, Neck) is then solved so the head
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
//      knee yaw (halfway between the legs' and the foot's, pulled toward
//      EgoPoser's knee by kKneeHint; the legs' yaw is the pelvis's turned
//      at the hips toward diagonal travel), the foot to its yaw. The knee flexes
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
//      bones outside it (the origin bones above the Root, the LOD mesh
//      carriers under bone 0) stay as the animation left them.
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

// SMPL-H joints (skeleton.md "SMPL-H 22-joint map"). [0] = left.
inline constexpr int kJointPelvis = 0, kJointHead = 15;
inline constexpr int kJointKnee[2] = {4, 5}, kJointAnkle[2] = {7, 8};
inline constexpr int kJointWrist[2] = {20, 21}, kJointElbow[2] = {18, 19};
inline constexpr int kJointChest = 9, kJointCollar[2] = {13, 14}, kJointShoulder[2] = {16, 17};
inline constexpr int kJointHip[2] = {1, 2};

// The chain the spine fit solves: its joints, then the head bone it ends at.
inline constexpr int kSpineJoints = 4;

// The bones the solve uses, as indices into this skeleton (resolve_bones()).
// The player models' skeletons differ (89–116 bones,
// reverse_engineering/player_models.md), so nothing is a fixed index. [0] = left.
struct Bones {
    int root = -1, hips = -1, spine1 = -1, spine2 = -1, chest = -1, neck = -1, head = -1;
    int eye[2] = {-1, -1};  // bone_eyeball_left/right
    int thigh[2] = {-1, -1}, shin[2] = {-1, -1}, foot[2] = {-1, -1}, toe[2] = {-1, -1};
    int shoulder[2] = {-1, -1}, bicep[2] = {-1, -1}, forearm[2] = {-1, -1}, hand[2] = {-1, -1};
    int middle1[2] = {-1, -1};
    // The palm helpers (children of the hands): the hand hardpoints a held
    // gun's grip sits on, gun frame == palm frame (weapon_attachment.md).
    int palm[2] = {-1, -1};
    // SMPL-H joint -> bone: pelvis Root, hips/knees/ankles/feet the leg chain,
    // spine1-3 Spine1/Spine2/Chest, neck, collars the shoulders (clavicles),
    // head, shoulders/elbows/wrists Bicep/ForeArm/Hand.
    int joint[kJoints] = {};
    int spine[kSpineJoints + 1] = {};  // Spine1, Spine2, Chest, Neck, Head
    // Which bones came from the hierarchy fallback, not their hash (bit per
    // fallback: kFallback*). 0 on every stock player skeleton.
    uint32_t fallback = 0;
};
inline constexpr uint32_t kFallbackFoot = 1u << 0, kFallbackToe = 1u << 2, kFallbackPalm = 1u << 4;  // << side

// The game skeleton as init() needs it (reference pose, parent-relative).
// name_hash: per bone, the hash of its name (the hkaBone name is the 8-hex-
// digit hash string; game::hka_bone_name_hash), 0 = unknown.
struct Skeleton {
    int bones = 0;
    const int16_t *parent = nullptr;
    const uint32_t *name_hash = nullptr;
    const Vec3 *ref_t = nullptr;
    const Quat *ref_q = nullptr;
};

// Resolves the solve's bones by name hash (skeleton.md "Bone resolution"):
// the named bones by the hash of their name; foot, toe and palm (names not
// recovered) by their raw hash, else the hierarchy (the shin's only child, the
// foot's only child, the hand's only leaf child). Then checks the chains'
// parents. False (reason: what is missing or wrong; static storage) when a
// bone is missing, ambiguous or misplaced.
bool resolve_bones(const Skeleton &skel, Bones &out, const char **reason);

// SMPL-H rest joints (T-pose, canonical frame, metres) and parents, and the
// grip -> wrist mapping derived from the template's hand (the server's,
// poser_shm::RestSkeleton; docs/egoposer.md "Grip -> wrist").
struct SmplRest {
    int32_t parent[kJoints];
    Vec3 joint[kJoints];
    float eye_height = 0;    // the template's eyes above its soles, metres
    float head_height = 0;   // the template's head joint (15) above its soles, metres
    Quat grip_rot[2];        // R_wrist = R_grip · grip_rot (left, right)
    Vec3 grip_offset[2];     // the wrist joint from the grip origin, wrist frame, metres
};

// Precomputed per skeleton pair (init()).
struct Rig {
    bool ok = false;
    int bones = 0;
    Bones bone;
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
    // The template's rest pelvis joint above its soles (template metres):
    // EgoPoser's standing pelvis height (EgoFeatures::posture).
    float smpl_pelvis_h = 0.0f;
};

// False (rig.ok false, reason set) when the skeleton lacks a bone the solve
// needs (resolve_bones) or its rest doesn't fit.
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
// The support hand's palm frame (its palm helper, Bones::palm) in the gun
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
    Vec3 step_from;         // stepping: where the step started (the flat lock), world
    float step_from_yaw = 0;
    float step_from_pitch = 0;  // stepping: the foot's roll at the start (+ heel lifted)
    float step_from_lift = 0;   // stepping: the target's height above the ground at the start (re-planned in the air)
    float step_u = 0.0f;    // stepping: progress 0..1
    float step_s = 0.0f;    // stepping: its duration, s
    float step_arc = 0.0f;  // stepping: the ankle's peak lift, m
    bool phase_driven = false;  // stepping: a gait-cycle swing (its progress is the cycle's phase)
    bool articulated = false;   // planted by a gait touchdown: its roll follows the gait's articulation
    float strike = 0.0f;        // stepping: the landing contact's roll, -1 heel first (forward) .. +1 forefoot first
    Vec3 target;            // the last target, model space
    Vec3 target_world;      // ... in the world, and the foot's pitch then (a swing re-planned in flight starts there)
    float target_pitch = 0;
    float heel_h = 0;       // stepping: the heel's height above the ground at the target, m (diagnostic)
    // A gait swing's human profile (foot_plant's), kept from its first
    // frame: launched, a swing doesn't turn round or fold away in the air
    // when the motion reverses through standing. The peak knee flexion
    // (radians), the walk -> run and run -> sprint blends of the curves, the
    // motion's shares along the legs (forward, backward) and across them, and
    // the profile's weight (the fade-in by speed).
    struct SwingProfile {
        float knee = 0, run = 0, sprint = 0;
        float fwd = 1, back = 0, lat = 0;
        float weight = 0;
    } swing;
    bool swing_set = false;
    bool settled = false;   // planted last frame (the slide is measured from there)
    Vec3 ankle_world;       // the posed ankle last frame, world
};
struct Plant {
    bool started = false;   // the feet are placed
    Vec3 root_world;        // the Root last frame, world (the velocity)
    Vec3 velocity;          // the Root's horizontal world velocity, smoothed, m/s
    // The Root's offset along EgoPoser's head -> pelvis line from where the
    // seeded spine spans to the head, applied last frame, m (+ down; eased:
    // body_retarget::solve step 2c): EgoPoser's posture, the spine's share.
    float hip_offset = 0;
    // EgoPoser's posture as applied (solve() step 2c: 1 = straight legs,
    // smoothed), and its standing reference: EgoFeatures::posture while
    // standing, learned slowly (EgoPoser's standing pelvis reads 1.00-1.06 of
    // its rest height live). The reference outlives reset(): it is the
    // player's and EgoPoser's, not the character's.
    float posture = 1;
    float stand_ref = 1;
    // The gait cycle (foot_plant: moving faster than a walk's start): on, its
    // phase (0..1; the left foot at it, the right half a cycle on) and its
    // frequency (Hz, smoothed).
    bool gait = false;
    float phase = 0;
    float cycle_hz = 0;
    // The legs' turn at the hips away from the pelvis's facing (radians,
    // foot_plant::legs_turn, eased) and the travel direction's angle from
    // the facing (radians).
    float legs_turn = 0;
    float travel = 0;
    FootPlant foot[2];
    void reset()
    {
        const float r = stand_ref;
        *this = Plant{};
        stand_ref = r;
    }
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
    // Spine1, Spine2, Chest, Neck, Head (Bones::spine).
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
    // ground there); how far the feet would pull the Root below the
    // posture's hip (m; the reach drop before 2026-12-25, measured, not
    // applied) and whether that would pass the straight spine; whether the
    // straight-spine cap limited the posture's own offset.
    float leg_gap[2] = {};
    float reach_drop = 0;
    bool reach_drop_capped = false, posture_capped = false;
    // The gait cycle: on this frame, its frequency (Hz) and duty factor (the
    // share of a cycle each foot stands); a landing kept from crossing the
    // other foot; the stance travel per step (m, the hip's travel over a
    // standing foot) the legs carry in exact contact at this hip height and
    // the one the gait plans; the stance feet's slip (m/s, along the motion:
    // the speed past what the gait carries).
    bool gait = false;
    float cycle_hz = 0, duty = 0;
    bool crossing_fixed[2] = {};
    float stance_carry = 0, stance_demand = 0, slip = 0;
    // The gait's shape: the stride (m, one foot's touchdown to its next over
    // the ground the legs carry) as planned at this cadence and the human
    // gait's for the speed; a foot touching down or lifting off this frame,
    // its ankle target's distance ahead of the hip joints' midpoint along the
    // motion then (m, - behind) and each foot's pitch (deg, + heel lifted).
    float stride = 0, stride_human = 0;
    bool touchdown[2] = {}, liftoff[2] = {};
    float gait_lead[2] = {};
    float foot_pitch_deg[2] = {};
    // Direction and swing (0 without a tracked head): the travel direction's
    // angle from the pelvis's facing (EgoPoser's pelvis yaw; deg, signed, +
    // toward the left) and the legs' turn toward it at the hips (deg); as
    // posed, each hip's rotation (the knee's hinge from the pelvis's
    // lateral, deg, + external) and abduction (the thigh out of the
    // pelvis's sagittal plane, deg, + out), the spine's twist the solve
    // added (the chest's yaw from the pelvis's against EgoPoser's, deg) and
    // a touchdown's foot progression angle (the foot's yaw from the travel
    // direction, deg); a touchdown's ankle across the legs from its own hip
    // joint (m, + outward) and the hip abduction's lateral reach (m); a
    // swinging foot's heel height above the ground (m, 0 standing); the
    // human swing's peak knee flexion (deg) and peak heel height (m) for the
    // gait's speed and direction (the gait cycle's frames).
    float travel_deg = 0, legs_turn_deg = 0;
    float hip_rot_deg[2] = {}, abduct_deg[2] = {};
    float spine_twist_deg = 0;
    float td_progression_deg[2] = {};
    float td_lateral[2] = {};
    float lateral_limit = 0;
    float swing_heel[2] = {};
    float swing_knee_human_deg = 0, swing_heel_human = 0;
    // The hip height from EgoPoser's posture (0 without a tracked head or
    // seated): its posture value raw (EgoFeatures::posture), its standing
    // reference (Plant::stand_ref) and as applied (1 = straight legs); the Root below its
    // straight-legged height (legs straight down to the ground at the rest
    // stance), m, where the seeded spine would put it (the old placement),
    // where EgoPoser's posture puts it, and as posed; how far the spine fit
    // was asked to shorten the chain (m along the head -> pelvis line, + =
    // compressed against the seeded spine, - = stretched), and how much of a
    // wanted raise it couldn't take (left to the knees, m); each knee's flexion
    // away from the leg's straightest (deg, 0 = straight).
    float posture_raw = 0, stand_ref = 0, posture = 0;
    float hip_below_naive = 0, hip_below_posture = 0, hip_below_posed = 0;
    float spine_took = 0, knees_took = 0;
    float knee_flex_deg[2] = {};
    bool posture_on = false;
    // The arms' reach (0 when no IK): the shoulder joint (bicep) to the hand
    // target over the arm's length (bicep -> forearm -> hand; 1 = straight,
    // more = out of reach), the shoulder's offset from the posed eyes and the
    // shoulder -> target direction (unit) in the body's frame (the pelvis's
    // yaw: x left, y up, z forward), the elbow's bend after the IK (deg, 0 =
    // straight) and the collar's shoulder displacement as placed (m).
    float arm_straight[2] = {};
    Vec3 shoulder_from_eye[2];
    Vec3 arm_dir[2];
    float elbow_flex_deg[2] = {};
    float collar_disp[2] = {};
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
    // The leg posture: its pelvis's height above the floor (STAGE y, player
    // metres) over its own standing pelvis height (the template's rest
    // pelvis above its soles, in player metres: unscaled as the server
    // unscales), so 1 = standing tall, 0.5 = the pelvis at half height.
    // Proportion-free: the solve applies it to the character's own
    // straight-legged hip height (solve() step 2c).
    float posture = 1;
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
