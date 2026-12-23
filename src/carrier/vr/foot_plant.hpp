// Procedural stepping for the body solve (docs/full_body.md "Legs"): where
// each ankle stands, and which way the foot points. Internal to
// body_retarget::solve (the state is body_retarget::Plant).
//
// EgoPoser's legs are not used: the feet follow the placed pelvis. Each foot
// is either
//   planted: locked at a place in the world on the ground, flat, at a locked
//            yaw; when the leg can't reach it, the heel lifts (toe-off,
//            pivoting about the toe) before it steps;
//   step:    moving from where it was planted to its rest spot in an arc, then
//            planting there.
// The rest spot is the character's reference stance under the pelvis (turned
// by the pelvis's yaw), led by the pelvis's world velocity over half a step,
// so the same rule steps for walking in the room, stick locomotion and turns.
// A planted foot steps when it is farther than kStepDist from its spot,
// turned more than kStepTurnDeg from the pelvis, or out of the leg's reach;
// one foot at a time, except for reach (the leg would drag the foot). A step
// goes to the spot even when the leg can't reach the ground there.
#pragma once

#include "vr/body_retarget.hpp"

namespace mc2vr::body_retarget::foot_plant {

// This frame's rest stance (model space).
struct Stance {
    Vec3 spot[2];        // each ankle's rest place, on the ground, led by the velocity
    float yaw[2] = {};   // each foot's rest yaw (model, radians, away from the reference pose)
    float step_s = 0;    // a step begun this frame takes this long
};

// The yaw angle of q (radians about +Y; 0 = q keeps +Z on the floor).
float yaw_angle(Quat q);
// An angle wrapped to (−π, π].
float wrap(float a);

// Per frame, after the Root is placed (before the drop): the pelvis's world
// velocity, and the stance at the Root (root: model space; pelvis_yaw: the
// Root's model yaw away from its reference pose). A fresh or reset state, or
// a jump of the Root in the world (a teleport), plants both feet at their
// spots.
void begin(const Rig &rig, const Inputs &in, Plant &plant, Vec3 root, float pelvis_yaw, const float ground_ankle[2],
           Stance &st);

// The nearest a foot's ankle can come to the hip this frame: a planted foot's
// ankle with the heel lifted to the most (the toe-off), a stepping foot's
// target (desired()). What the pelvis drop measures: a planted foot within
// tiptoe reach lifts its heel rather than pulling the pelvis down.
Vec3 nearest_ankle(const Rig &rig, const Inputs &in, const FootPlant &f, const Stance &st, int side,
                   float ground_ankle);

// The target a foot's mode wants this frame (model space, the step's arc not
// included).
Vec3 desired(const Inputs &in, const FootPlant &f, const Stance &st, int side, float ground_ankle);

// After the drop: the spots pulled into the legs' reach, each planted foot's
// toe-off (the heel lift that keeps it in reach), then which planted feet
// step (hip: the hip joints, reach and leg_length: the legs'). Returns why
// each began a step this frame.
void decide(const Rig &rig, const Inputs &in, Plant &plant, Stance &st, const float ground_ankle[2],
            const Vec3 hip[2], const float reach[2], const float leg_length[2], StepWhy began[2]);

// This frame's target (desired + the step's arc, or a planted foot's toe-off)
// and the foot's model yaw and heel lift (radians about its lateral axis,
// positive lifts the heel); advances a step by Inputs::dt, and a finished
// step plants.
Vec3 advance(const Rig &rig, const Inputs &in, FootPlant &f, const Stance &st, int side, float ground_ankle,
             float *yaw, float *pitch);

// After the leg IK: the slide of a planted ankle (posed, model space) in the
// world since the last frame, m (0 unless planted flat on both frames).
float settle(const Inputs &in, FootPlant &f, Vec3 ankle);

}  // namespace mc2vr::body_retarget::foot_plant
