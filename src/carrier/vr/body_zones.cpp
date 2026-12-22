// Body zones — see body_zones.hpp.

#include "vr/body_zones.hpp"

#include <cmath>
#include <cstdio>

namespace mc2vr::body_zones {

namespace {

using math::Quat;

// The yaw part of a STAGE rotation (its twist about +Y).
Quat yaw_twist(Quat q)
{
    const float n = q.y * q.y + q.w * q.w;
    if (n < 1e-8f) return Quat{};
    const float k = 1.0f / std::sqrt(n);
    return {0.0f, q.y * k, 0.0f, q.w * k};
}

} // namespace

HandView read_view(const interaction::Frame &f, int hand)
{
    HandView v{};
    v.hand = hand;
    v.palm_ok = f.hand[hand].palm_ok;
    v.palm = f.hand[hand].palm;
    if (!f.grip_ok(hand)) return v;
    const Quat yaw = yaw_twist(math::normalized(f.head.rot));
    v.stage_ok = true;
    v.pos = math::rotate(math::conj(yaw), f.hand[hand].grip.pos - f.head.pos);
    v.dist = math::length(v.pos);
    return v;
}

Shoulder shoulder(const HandView &v)
{
    if (!v.stage_ok) return kNoShoulder;
    if (v.pos.y > -kShoulderBelowEyes && v.pos.z > kShoulderBehindEyes && v.dist < kShoulderReach)
        return v.pos.x >= 0.0f ? kRightShoulder : kLeftShoulder;
    return kNoShoulder;
}

const char *shoulder_name(Shoulder s)
{
    return s == kRightShoulder ? "right" : s == kLeftShoulder ? "left" : "none";
}

void describe(const HandView &v, char *out, size_t n)
{
    if (!v.stage_ok) {
        snprintf(out, n, "no tracked frame");
        return;
    }
    snprintf(out, n, "hand from HMD right %.2f up %.2f back %.2f dist %.2f m (shoulder: up > %.2f, back > %.2f, dist < "
             "%.2f)", v.pos.x, v.pos.y, v.pos.z, v.dist, -kShoulderBelowEyes, kShoulderBehindEyes, kShoulderReach);
}

} // namespace mc2vr::body_zones
