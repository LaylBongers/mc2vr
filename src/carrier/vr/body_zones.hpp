// Body zones (docs/interaction_providers.md "Body zones"): where a tracked hand is
// relative to the tracked head, for the interactions that live on the body
// (the shoulder slots today; belt / PDA holsters later). Engine-agnostic:
// reads only the interaction frame.
//
// Zones test the hand's tracked controller against the tracked head, in real
// (player) metres, in the head's yaw frame (right, up, back; STAGE): no
// character dimensions enter, so the playspace scale doesn't either.
#pragma once

#include <cstddef>

#include "vr/interaction.hpp"
#include "vr/vec_math.hpp"

namespace mc2vr::body_zones {

// A hand this frame, from the interaction frame.
struct HandView {
    int hand;
    bool palm_ok;   // the character's palm hardpoint (game world)
    math::Vec3 palm;
    bool stage_ok;  // the tracked head and this hand's controller
    math::Vec3 pos; // the controller relative to the HMD in the head-yaw frame: x right, y up, z back (m)
    float dist;     // |pos|
};
HandView read_view(const interaction::Frame &f, int hand);

// ---- the shoulder zones (the weapon slots; comfort tuning OPEN) ----
// A hand is in a shoulder zone when it is
//   - no lower than kShoulderBelowEyes under the HMD (roughly shoulder height),
//   - at least kShoulderBehindEyes behind the HMD's eye plane (the vertical
//     plane through the HMD, across its yaw), and
//   - within kShoulderReach of the HMD (a hand, not a tracking glitch);
// its side of the head's centre line picks the shoulder.
inline constexpr float kShoulderBelowEyes = 0.30f;
inline constexpr float kShoulderBehindEyes = 0.0f;
inline constexpr float kShoulderReach = 0.85f;

enum Shoulder : int { kNoShoulder = 0, kRightShoulder = 1, kLeftShoulder = 2 };
Shoulder shoulder(const HandView &v);
const char *shoulder_name(Shoulder s);  // "right", "left", "none"

// The hand's position from the HMD and the shoulder thresholds, for logs.
void describe(const HandView &v, char *out, size_t n);

} // namespace mc2vr::body_zones
