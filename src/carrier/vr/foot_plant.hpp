// The legs' feet for the body solve (docs/body_feet.md, docs/body_gait.md): where each
// ankle stands, which way the foot points and how far its heel is lifted.
// Internal to body_retarget::solve (the state is body_retarget::Plant).
//
// EgoPoser's legs are not used: the feet follow the placed pelvis. Each foot
// is either
//   planted: locked at a place in the world on the ground, at a locked yaw;
//            it rolls toward the hip by the least that keeps the leg
//            reaching it: onto its toes behind the hip (the toe-off,
//            pivoting about the toe joint), onto its heel ahead of it (in
//            the gait cycle from its articulation: the heel strike, the heel
//            rise); still out of reach, the straight leg points at it;
//   step:    moving from where it was planted to where it lands, in an arc,
//            taking the roll it will land with, then planting there; a gait
//            swing's hip and knee flexion follow human swing kinematics
//            between those ends (the foot from them).
// Two modes decide when a foot steps and where it lands:
//   - the stepper (standing, shuffling, turning; slower than kGaitExit): a
//     planted foot steps when farther than kStepDist from its rest spot under
//     the pelvis (led by the velocity), turned more than kStepTurnDeg from the
//     pelvis, or out of reach; one foot at a time, except for reach;
//   - the gait cycle (moving faster than kGaitEnter): one phase for both
//     feet, half a cycle apart; stride, cadence and duty factor a human
//     gait's for the speed, scaled by the leg (Froude number), up to a
//     sprint's; the landing ahead of the hips by the lead's share of the
//     stance. The gait's kinematics come before exact contact: under a
//     standing hip (the pelvis's height is the solve's, never the feet's) the
//     feet roll and the straight leg points at the rest. Speed past what the
//     gait carries slips the standing feet along the motion.
// A landing never crosses the other foot. The velocity is the pelvis's in
// the world, so walking in the room, the stick and turns go the same way.
#pragma once

#include "vr/body_retarget.hpp"

namespace mc2vr::body_retarget::foot_plant {

// This frame's rest stance (model space).
struct Stance {
    Vec3 rest[2];        // each ankle's rest place under the pelvis, on the ground (no lead)
    Vec3 spot[2];        // where a step goes: rest led by the velocity (a gait swing: its landing)
    float yaw[2] = {};   // each foot's rest yaw (model, radians, away from the reference pose)
    float step_s = 0;    // a step begun this frame takes this long
    Vec3 dir;            // the pelvis's direction of motion (model, horizontal unit; 0 standing)
    float articulate = 0;  // the gait articulation's fade-in by speed (0..1)
    // The human swing profile for this frame's gait (gait_update; a swing
    // takes it at its first frame: FootPlant::swing).
    FootPlant::SwingProfile swing;
};

// The yaw angle of q (radians about +Y; 0 = q keeps +Z on the floor).
float yaw_angle(Quat q);
// An angle wrapped to (−π, π].
float wrap(float a);

// Per frame, before the seed: the legs' turn at the hips away from the
// pelvis's facing (radians; facing: EgoPoser's pelvis yaw, model, which the
// pelvis keeps), from last frame's velocity: toward the direction of travel,
// within the hips' rotation range, so that diagonal motion is sagittal for
// the legs; to 0 toward pure sideways, where turning forward or into a
// backpedal are equally far; eased. *travel: the travel direction's angle
// from the facing (radians, 0 standing). Updates Plant::legs_turn.
float legs_turn(const Inputs &in, Plant &plant, float facing, float *travel);

// Per frame, after the Root is seeded (before the hip height): the pelvis's world
// velocity, and the stance at the Root (root: model space; pelvis_yaw: the
// Root's model yaw away from its reference pose, legs_yaw: the legs', that
// plus legs_turn). A fresh or reset state, or a jump of the Root in the
// world (a teleport), plants both feet at their spots.
void begin(const Rig &rig, const Inputs &in, Plant &plant, Vec3 root, float pelvis_yaw, float legs_yaw,
           const float ground_ankle[2], Stance &st);

// The nearest a foot's ankle can come to the hip this frame: a planted foot's
// ankle rolled to the most toward the hip (onto its toes behind it, onto its
// heel ahead of it), a stepping foot's target (desired()). The solve's
// diagnostic of how far the feet would pull the pelvis down (Output::reach_drop).
Vec3 nearest_ankle(const Rig &rig, const Inputs &in, const FootPlant &f, const Stance &st, int side,
                   float ground_ankle, Vec3 hip);

// The target a foot's mode wants this frame (model space, the step's arc not
// included).
Vec3 desired(const Inputs &in, const FootPlant &f, const Stance &st, int side, float ground_ankle);

// After the hip height (hip: the hip joints, reach and leg_length: the legs'): the
// mode; then the cycle's phase, lift-offs, touchdowns and landings, or the
// stepper's spots pulled into reach and which planted feet step; each planted
// foot's toe-off (the heel lift that keeps it in reach). Returns why each
// began a step this frame; fills out's gait and crossing fields.
void decide(const Rig &rig, const Inputs &in, Plant &plant, Stance &st, const float ground_ankle[2],
            const Vec3 hip[2], const float reach[2], const float leg_length[2], StepWhy began[2], Output *out);

// This frame's target (desired + the step's arc and roll, or a planted foot's
// roll through its rocker) and the foot's model yaw and pitch (radians about
// its lateral axis, positive lifts the heel); advances a stepper step by
// Inputs::dt, and a finished one plants (a gait swing's progress is the
// cycle's). hip, reach: the leg's (a swing's contact roll).
Vec3 advance(const Rig &rig, const Inputs &in, FootPlant &f, const Stance &st, int side, float ground_ankle, Vec3 hip,
             float reach, float *yaw, float *pitch);

// After the leg IK: the slide of a planted ankle (posed, model space) in the
// world since the last frame, m (0 unless planted flat on both frames).
float settle(const Inputs &in, FootPlant &f, Vec3 ankle);

}  // namespace mc2vr::body_retarget::foot_plant
