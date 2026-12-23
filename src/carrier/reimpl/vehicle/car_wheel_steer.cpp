// CarWheel_UpdateSteer — see car_wheel_steer.hpp.
// Follows the original (0x0044f6c0-0x0044fc41) block by block (scalar SSE;
// the reciprocal square root on the x87 as long double). "VR:" marks ours.

#include "reimpl/vehicle/car_wheel_steer.hpp"

#include <cstring>

#include "game/camera.hpp"
#include "game/vehicle.hpp"
#include "vr/steering_wheel.hpp"

namespace mc2vr::reimpl {

namespace {

using namespace game;

constexpr float kOne = 1.0f;       // [0x00b9b664]
constexpr float kHalf = 0.5f;      // [0x00bbb98c]
constexpr float kNegZero = -0.0f;  // [0x00bea764]
constexpr float kTwo = 2.0f;       // [0x00b92874]
constexpr float kEpsilon = 1e-4f;  // [0x00b977f8] (bits 0x38d1b717)
constexpr float kVisualRate = 5.0f;// [0x00b9b700]

float &f32(uint8_t *p, uintptr_t off) { return *reinterpret_cast<float *>(p + off); }
float *v3(uint8_t *p, uintptr_t off) { return reinterpret_cast<float *>(p + off); }

} // namespace

void CarWheel_UpdateSteer(uint8_t *wheel, uint8_t *action, float dt, uint8_t *body, float steer_in)
{
    uint8_t *const chassis = *reinterpret_cast<uint8_t **>(action + car_action::kChassis);
    float *const wheel_axle = v3(wheel, car_wheel::kAxle);
    float *const wheel_side = v3(wheel, car_wheel::kSide);
    if (wheel[car_wheel::kSteered] == 0) {
        std::memcpy(wheel_axle, chassis + 0xe0, 12);
        std::memcpy(wheel_side, chassis + 0x100, 12);
        return;
    }

    // The frame: the chassis x axis turned about the body's up (+0xf0) by
    // last step's applied angle (a first-order quaternion, normalized).
    const float *const up = reinterpret_cast<const float *>(body + 0xf0);
    const float ux = up[0], uy = up[1], uz = up[2];
    const float neg_half = kNegZero - f32(wheel, car_wheel::kApplied) * kHalf;
    float qx = neg_half * ux;
    float qy = uy * neg_half;
    float qz = uz * neg_half;
    const float n2 = qx * qx + qz * qz + qy * qy + kOne;
    const float inv = n2 != 0.0f ? (float)(1.0L / Float_Sqrt(n2)) : 0.0f;
    const float X = inv * qx, Y = qy * inv, Z = qz * inv, W = inv;
    const float w2h = W * W - kHalf;
    // The x axis (1, 0, 0) rotated: the original's four lanes as written.
    float v[4];
    v[0] = ((X * X + w2h) + W * 0.0f) * kTwo;
    v[1] = (Z * W + Y * X) * kTwo;
    v[2] = ((-Y) * W + Z * X) * kTwo;
    v[3] = (W * 0.0f + W * X) * kTwo;
    float axle[4];
    FUN_0088ed80(axle, reinterpret_cast<const float *>(body + 0xe0), v);
    wheel_axle[0] = axle[0];
    wheel_axle[1] = axle[1];
    wheel_axle[2] = axle[2];
    const float ax = wheel_axle[0], ay = wheel_axle[1], az = wheel_axle[2];
    wheel_side[0] = ay * uz - az * uy;
    wheel_side[2] = ax * uy - ay * ux;
    wheel_side[1] = az * ux - ax * uz;

    // The applied angle from the normalized state.
    const float max_angle = f32(wheel, car_wheel::kMaxAngle);
    const float applied = max_angle * f32(wheel, car_wheel::kSteerNorm);
    f32(wheel, car_wheel::kApplied) = applied;
    // The speed loss: k (scaled while coasting) · the speed fraction.
    float k = f32(action, car_action::kSpeedLoss);
    if (kEpsilon > f32(action, car_action::kThrottle)) {
        k = (kEpsilon > f32(action, car_action::kBrake) ? f32(action, car_action::kLossCoasting)
                                                        : f32(action, car_action::kLossNoThrottle)) *
            k;
    }
    const float loss = kOne - k * f32(action, car_action::kSpeedFrac);
    const float span = max_angle * loss;  // the reachable angle at this speed

    // VR: the held steering wheel's car: the angle is the hands', directly.
    const uint8_t *const component = *reinterpret_cast<uint8_t *const *>(action + car_action::kComponent);
    uint32_t owner = 0;
    if (component != nullptr) std::memcpy(&owner, component + kComponentOwner, sizeof(owner));
    if (steering_wheel::direct_for(owner)) {
        f32(wheel, car_wheel::kApplied) = span * steer_in;
    } else if (0.0f > f32(action, car_action::kSteerInertia)) {
        // Rate-limited: with the input released or reversed, damped toward 0 first.
        float inertia = 0.0f;
        bool damp = false;
        if (steer_in == 0.0f) {
            inertia = f32(action, car_action::kNoInputInertia);
            damp = true;
        } else if (0.0f > applied * steer_in) {
            inertia = f32(action, car_action::kDiffSignInertia);
            damp = true;
        }
        if (damp) f32(wheel, car_wheel::kApplied) = Math_DampToward(inertia, dt, applied, 0.0f);
        const float limit = f32(action, car_action::kLowSpeedLimit);
        float t;
        if (limit == 0.0f) {
            t = limit;
        } else {
            float s = f32(action, car_action::kSpeedKmh) / limit;
            if (!(kOne > s)) s = kOne;
            t = kOne - s;
        }
        const float cur = f32(wheel, car_wheel::kApplied);
        const float delta = span * steer_in - cur;
        const float high = f32(action, car_action::kSteerSpeed);
        const float step_max = ((f32(action, car_action::kLowSpeedRate) - high) * t + high) * loss * dt;
        const float step_min = kNegZero - step_max;
        float step;
        if (step_min > delta) {
            step = step_min;
        } else if (delta > step_max) {
            step = step_max;
        } else {
            step = delta;
        }
        f32(wheel, car_wheel::kApplied) = cur + step;
    } else {
        // Damped toward the target, with the input released or reversed by their inertias.
        float inertia = f32(action, car_action::kSteerInertia);
        if (steer_in == 0.0f) {
            inertia = f32(action, car_action::kNoInputInertia);
        } else if (0.0f > applied * steer_in) {
            inertia = f32(action, car_action::kDiffSignInertia);
        }
        f32(wheel, car_wheel::kApplied) = Math_DampToward(inertia, dt, applied, span * steer_in);
    }

    // The visual angle eases toward the applied angle's share of the reachable span.
    const float share = span == 0.0f ? 0.0f : f32(wheel, car_wheel::kApplied) / span;
    float rate = dt * kVisualRate;
    if (!(kOne > rate)) rate = kOne;
    const float visual = f32(wheel, car_wheel::kVisualAngle);
    f32(wheel, car_wheel::kVisualAngle) = (max_angle * share - visual) * rate + visual;
    f32(wheel, car_wheel::kSteerNorm) = max_angle == 0.0f ? 0.0f : f32(wheel, car_wheel::kApplied) / max_angle;
}

} // namespace mc2vr::reimpl
