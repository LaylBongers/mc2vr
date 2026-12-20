// Foot planting for the body solve (docs/full_body.md "Foot planting"):
// which target each ankle goes to, given EgoPoser's foot motion. Internal to
// body_retarget::solve (the state is body_retarget::Plant).
//
// Per foot, three modes:
//   swing:   EgoPoser's ankle relative to its pelvis (scaled, through P) from
//            the placed Root, lifted by its height above EgoPoser's contact
//            height; the foot keeps EgoPoser's rotation;
//   planted: locked at a place in the world at the ground, flat, with
//            EgoPoser's yaw; nothing about EgoPoser's foot moves it;
//   step:    a planted foot the leg can't keep (out of reach, or lagging its
//            EgoPoser place by more than the stride) moves to EgoPoser's place
//            on the ground in an arc, then plants there.
// Stance (swing <-> planted) follows EgoPoser's ankle: planted when it is
// near the contact height and slow, released when it lifts or moves fast
// (hysteresis between the two). Swing <-> planted changes fade the target
// over kBlendS.
#pragma once

#include "vr/body_retarget.hpp"

namespace mc2vr::body_retarget::foot_plant {

// EgoPoser's stance signals from a new body (Inputs::body_grid changed;
// Inputs::stance_ankle):
// the contact height, each ankle's lift above it and its smoothed speed.
void observe(const Rig &rig, const Inputs &in, Plant &plant);

// The swing <-> planted changes EgoPoser's stance asks for (and a step that
// EgoPoser's foot lifts out of becomes a swing). swing: this frame's swing
// targets, ground_ankle: the planted ankle height (model y), per foot.
void stance(const Inputs &in, Plant &plant, const Vec3 swing[2], const float ground_ankle[2]);

// The target a foot's mode wants (model space), before the fade.
Vec3 desired(const Inputs &in, const FootPlant &f, Vec3 swing, float ground_ankle);

// The fade's current offset (added to desired()).
Vec3 fade(const FootPlant &f);

// After the Root is placed: a planted foot the leg can't reach (hip: its
// hip joint, reach: the leg's), or that lags its swing target by more than
// the stride, steps, when the step's end is reachable. Past the stride it
// waits for the other foot to be planted (one foot at a time, as in walking);
// out of reach it doesn't (the leg would drag the foot). Returns true when a
// step began.
bool keep_or_step(const Inputs &in, FootPlant &f, Vec3 swing, float ground_ankle, Vec3 hip, float reach,
                  float leg_length, bool other_planted);

// This frame's target (desired + fade); advances the step, the fade and the
// rotation blend by Inputs::dt; a finished step plants (or swings, when
// EgoPoser's foot is moving).
Vec3 advance(const Inputs &in, FootPlant &f, Vec3 swing, float ground_ankle, float leg_length);

// After the leg IK: the slide of a settled planted ankle (posed, model
// space) in the world since the last frame, m (0 when not settled on both).
float settle(const Inputs &in, FootPlant &f, Vec3 ankle);

}  // namespace mc2vr::body_retarget::foot_plant
