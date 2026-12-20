// Foot planting — see foot_plant.hpp.

#include "vr/foot_plant.hpp"

#include <cmath>

namespace mc2vr::body_retarget::foot_plant {

using math::conj;
using math::dot;
using math::length;
using math::rotate;

namespace {

// Stance thresholds, on EgoPoser's ankle (player metres). Measured offline
// (EgoPoser standing still with natural sway and head turns, exact inputs,
// 5.5 s at 60 Hz, docs/full_body.md): its two ankles' heights differ by at
// most 0.6 cm, and its ankles drift horizontally at up to 0.31 m/s (p99 0.27)
// although the body stands. A real step lifts the ankle well over 3 cm and
// moves it at over 1 m/s.
constexpr float kPlantLift = 0.015f;    // planted below this lift ...
constexpr float kPlantSpeed = 0.3f;     // ... and this smoothed speed, m/s
constexpr float kReleaseLift = 0.03f;   // released above this lift (5x the standing spread) ...
constexpr float kReleaseSpeed = 0.6f;   // ... or this speed (2x the standing drift), m/s
constexpr float kSpeedTau = 0.1f;       // speed smoothing, s (EgoPoser's per-sample jitter)
// The contact height follows a lower foot at once and a rising one with
// this time constant: EgoPoser's bias rises over a few tenths of a second
// when the head pitches down (3 cm offline), and a foot is in the air for
// about 0.1 s in brisk walking with both feet briefly off.
constexpr float kContactRiseTau = 0.25f;
// A body gap this long (s) restarts the speed (no difference across it).
constexpr float kMaxBodyGap = 0.25f;
constexpr float kGridDt = 1.0f / 60.0f;  // the sample grid
// Swing <-> planted fade, s: the target and the foot's rotation.
constexpr float kBlendS = 0.1f;
// The catch-up step: a normal gait's swing phase (about 40% of a 1 s cycle)
// and an ankle arc of a tenth of the leg (about 9 cm for the character).
constexpr float kStepS = 0.35f;
constexpr float kStepArc = 0.1f;   // x leg length
// A planted foot may lag its EgoPoser place by half a walking step: a step is
// about 0.4 of the body height, 0.8 of the leg length.
constexpr float kStride = 0.4f;    // x leg length

Vec3 to_world(const Inputs &in, Vec3 p) { return in.world_t + rotate(in.world_q, p); }
Vec3 to_model(const Inputs &in, Vec3 p) { return rotate(conj(in.world_q), p - in.world_t); }

float horizontal(Vec3 v) { return std::sqrt(v.x * v.x + v.z * v.z); }

bool plantable(const FootPlant &f) { return f.lift < kPlantLift && f.speed < kPlantSpeed; }
bool released(const FootPlant &f) { return f.lift > kReleaseLift || f.speed > kReleaseSpeed; }

// The planted ankle at a model-space point: on the ground.
Vec3 on_ground(Vec3 p, float ground_ankle) { return {p.x, ground_ankle, p.z}; }

// A swing <-> planted change: the target fades from where it was.
void change(const Inputs &in, FootPlant &f, FootMode mode, Vec3 swing, float ground_ankle)
{
    f.mode = mode;
    f.blend_from = f.target - desired(in, f, swing, ground_ankle);
    f.blend_u = 0.0f;
}

void plant_at(const Inputs &in, FootPlant &f, Vec3 model_point, float ground_ankle)
{
    f.lock = to_world(in, on_ground(model_point, ground_ankle));
}

} // namespace

void observe(const Rig &rig, const Inputs &in, Plant &plant)
{
    if (plant.started && in.body_grid == plant.grid) return;
    float h[2];
    Vec3 a[2];
    for (int s = 0; s < 2; s++) {
        a[s] = in.joint_pos[kJointAnkle[s]];
        h[s] = a[s].y - rig.smpl_ankle_h[s] / in.template_scale;
    }
    const float low = std::fmin(h[0], h[1]);
    const float dt = (float)(in.body_grid - plant.grid) * kGridDt;
    const bool fresh = !plant.started || !(dt > 0.0f) || dt > kMaxBodyGap;
    if (!plant.started) {
        plant.contact = low;
    } else if (low < plant.contact) {
        plant.contact = low;
    } else {
        plant.contact += (low - plant.contact) * (1.0f - std::exp(-dt / kContactRiseTau));
    }
    for (int s = 0; s < 2; s++) {
        FootPlant &f = plant.foot[s];
        if (fresh) {
            f.speed = 0.0f;
        } else {
            const float v = horizontal(a[s] - f.ego_prev) / dt;
            f.speed += (v - f.speed) * (1.0f - std::exp(-dt / kSpeedTau));
        }
        f.ego_prev = a[s];
        f.lift = std::fmax(0.0f, h[s] - plant.contact);
    }
    plant.started = true;
    plant.grid = in.body_grid;
}

Vec3 desired(const Inputs &in, const FootPlant &f, Vec3 swing, float ground_ankle)
{
    switch (f.mode) {
    case FootMode::kPlanted: return on_ground(to_model(in, f.lock), ground_ankle);
    case FootMode::kStep: {
        const Vec3 from = on_ground(to_model(in, f.step_from), ground_ankle);
        const Vec3 to = on_ground(swing, ground_ankle);
        const float u = std::fmin(1.0f, f.step_u);
        const float e = u * u * (3.0f - 2.0f * u);  // smoothstep: no jolt at either end
        return from + (to - from) * e;              // the arc: advance()
    }
    case FootMode::kSwing: break;
    }
    return swing;
}

Vec3 fade(const FootPlant &f) { return f.blend_from * (1.0f - f.blend_u); }

void stance(const Inputs &in, Plant &plant, const Vec3 swing[2], const float ground_ankle[2])
{
    for (int s = 0; s < 2; s++) {
        FootPlant &f = plant.foot[s];
        switch (f.mode) {
        case FootMode::kSwing:
            if (plantable(f)) {
                plant_at(in, f, swing[s], ground_ankle[s]);
                change(in, f, FootMode::kPlanted, swing[s], ground_ankle[s]);
            }
            break;
        case FootMode::kPlanted:
        case FootMode::kStep:
            if (released(f)) change(in, f, FootMode::kSwing, swing[s], ground_ankle[s]);
            break;
        }
    }
}

bool keep_or_step(const Inputs &in, FootPlant &f, Vec3 swing, float ground_ankle, Vec3 hip, float reach,
                  float leg_length, bool other_planted)
{
    if (f.mode != FootMode::kPlanted) return false;
    const Vec3 at = on_ground(to_model(in, f.lock), ground_ankle);
    const Vec3 to = on_ground(swing, ground_ankle);
    const bool out_of_reach = length(at - hip) > reach + 1e-4f;
    const bool lagging = horizontal(at - to) > kStride * leg_length && other_planted;
    // Stepping helps only if the step's end is in reach (not when the eyes are
    // above what the straight body spans: then the foot stays and the gap shows).
    if (!(out_of_reach || lagging) || length(to - hip) > reach) return false;
    f.mode = FootMode::kStep;
    f.step_from = f.lock;
    f.step_u = 0.0f;
    return true;
}

Vec3 advance(const Inputs &in, FootPlant &f, Vec3 swing, float ground_ankle, float leg_length)
{
    const float dt = std::fmax(0.0f, in.dt);
    if (f.mode == FootMode::kStep) {
        f.step_u += dt / kStepS;
        if (f.step_u >= 1.0f) {
            if (plantable(f)) {
                plant_at(in, f, swing, ground_ankle);
                f.mode = FootMode::kPlanted;  // where the step ends: no fade needed
            } else {
                change(in, f, FootMode::kSwing, swing, ground_ankle);
            }
        }
    }
    Vec3 t = desired(in, f, swing, ground_ankle) + fade(f);
    if (f.mode == FootMode::kStep) t.y += kStepArc * leg_length * std::sin(3.14159265f * f.step_u);
    f.target = t;
    f.blend_u = std::fmin(1.0f, f.blend_u + dt / kBlendS);
    const float flat = f.mode == FootMode::kSwing ? 0.0f : 1.0f;
    f.flat = flat > f.flat ? std::fmin(flat, f.flat + dt / kBlendS) : std::fmax(flat, f.flat - dt / kBlendS);
    return t;
}

float settle(const Inputs &in, FootPlant &f, Vec3 ankle)
{
    const Vec3 w = to_world(in, ankle);
    const bool settled = f.mode == FootMode::kPlanted && f.blend_u >= 1.0f;
    const float slide = settled && f.settled ? horizontal(w - f.ankle_world) : 0.0f;
    f.settled = settled;
    f.ankle_world = w;
    return slide;
}

}  // namespace mc2vr::body_retarget::foot_plant
