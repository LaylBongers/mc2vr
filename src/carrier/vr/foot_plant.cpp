// Procedural stepping — see foot_plant.hpp.

#include "vr/foot_plant.hpp"

#include <cmath>

namespace mc2vr::body_retarget::foot_plant {

using math::conj;
using math::dot;
using math::length;
using math::rotate;

namespace {

constexpr float kPi = 3.14159265358979f;

// A planted foot steps when farther than this from its spot (x leg length,
// about 13 cm for the character): above the pelvis's standing sway, below a
// deliberate shift of the weight.
constexpr float kStepDist = 0.15f;
// ... or turned this far from the pelvis (snap turns are 30-45°).
constexpr float kStepTurnDeg = 40.0f;
// A step's duration: a normal gait's swing phase at walking speed, shorter at
// speed so the stride stays within kLeadMax.
constexpr float kStepS = 0.35f;
constexpr float kStepMinS = 0.15f;
// The spot leads the pelvis by its velocity over half a step (the foot lands
// as far ahead as the body will move past it), at most this far (x leg).
constexpr float kLeadMax = 0.35f;
// The ankle's arc: half the step's length, at most a tenth of the leg
// (about 9 cm), at least 2 cm.
constexpr float kArcMax = 0.1f;
constexpr float kArcMin = 0.02f;
// Velocity smoothing, s, and a jump of the Root in the world (one frame, m)
// that re-plants instead of stepping.
constexpr float kVelocityTau = 0.1f;
constexpr float kTeleport = 1.5f;
// A spot is kept within this share of the leg's reach from the hip (a step
// never ends on a straight leg).
constexpr float kSpotReach = 0.97f;
// While moving, a step is shorter than the standing foot's remaining stance
// (how much farther it can trail before the leg can't reach it, over the
// speed) by this share, so the swinging foot lands before the standing one
// must leave: single support at walking speeds.
constexpr float kSwingShare = 0.8f;
// Moving, for the stepping rules: the pelvis's horizontal speed above this
// (m/s; well above its standing sway).
constexpr float kMovingSpeed = 0.2f;
// Toe-off: a planted foot the leg can't reach lifts its heel, pivoting about
// its toe (the ball of the foot) up to this angle, before it steps.
constexpr float kToeOffMaxDeg = 45.0f;
// A foot the leg can't reach steps only when that brings it this much closer
// to the hip (m): with the legs short of the ground even under the hip, a
// foot already there stays instead of stepping every frame.
constexpr float kReachGain = 0.02f;

Vec3 to_world(const Inputs &in, Vec3 p) { return in.world_t + rotate(in.world_q, p); }
Vec3 to_model(const Inputs &in, Vec3 p) { return rotate(conj(in.world_q), p - in.world_t); }

float horizontal(Vec3 v) { return std::sqrt(v.x * v.x + v.z * v.z); }
Vec3 on_ground(Vec3 p, float ground_ankle) { return {p.x, ground_ankle, p.z}; }
float smoothstep(float u) { return u * u * (3.0f - 2.0f * u); }

// The world's yaw over model space (the character stands upright).
float world_yaw(const Inputs &in) { return yaw_angle(in.world_q); }

Quat axis_angle(Vec3 unit_axis, float a)
{
    const float h = std::sin(0.5f * a);
    return {unit_axis.x * h, unit_axis.y * h, unit_axis.z * h, std::cos(0.5f * a)};
}

// The ankle of a flat foot at `at` (model) with its heel lifted by pitch:
// pivoted about its toe joint (the reference toe offset turned to the yaw).
// The pivot axis is the foot's lateral (up x forward); positive lifts the
// heel.
Vec3 toe_pivot(const Rig &rig, int side, Vec3 at, float yaw, float pitch)
{
    if (pitch == 0.0f) return at;
    const Quat y = math::quat_yaw(yaw);
    const Vec3 toe = at + rotate(y, rig.ref_model_t[bone::kToe[side]] - rig.ref_model_t[bone::kFoot[side]]);
    const Vec3 axis = rotate(y, Vec3{1, 0, 0});
    return toe + rotate(axis_angle(axis, pitch), at - toe);
}

void plant_at(const Inputs &in, FootPlant &f, Vec3 model_point, float model_yaw, float ground_ankle)
{
    f.mode = FootMode::kPlanted;
    f.pitch = 0.0f;
    f.lock = to_world(in, on_ground(model_point, ground_ankle));
    f.lock_yaw = wrap(model_yaw + world_yaw(in));
}

} // namespace

float yaw_angle(Quat q)
{
    const Vec3 f = rotate(q, Vec3{0, 0, 1});
    if (f.x * f.x + f.z * f.z < 1e-8f) return 0.0f;
    return std::atan2(f.x, f.z);
}

float wrap(float a)
{
    while (a > kPi) a -= 2.0f * kPi;
    while (a <= -kPi) a += 2.0f * kPi;
    return a;
}

void begin(const Rig &rig, const Inputs &in, Plant &plant, Vec3 root, float pelvis_yaw, const float ground_ankle[2],
           Stance &st)
{
    const float dt = std::fmax(0.0f, in.dt);
    const Vec3 root_world = to_world(in, root);
    bool fresh = !plant.started;
    if (!fresh && horizontal(root_world - plant.root_world) > kTeleport) fresh = true;
    if (fresh) {
        plant.velocity = {};
    } else if (dt > 0.0f) {
        const Vec3 d = root_world - plant.root_world;
        const Vec3 v = {d.x / dt, 0.0f, d.z / dt};
        plant.velocity = plant.velocity + (v - plant.velocity) * (1.0f - std::exp(-dt / kVelocityTau));
    }
    plant.root_world = root_world;

    // The lead, in model space: the velocity over half a step, the step
    // shortened at speed so the lead stays within kLeadMax.
    const float leg = rig.thigh_len[0] + rig.shin_len[0];
    const Vec3 v = rotate(conj(in.world_q), plant.velocity);
    const float speed = horizontal(v);
    const float lead_max = kLeadMax * leg;
    st.step_s = speed > 1e-4f ? std::fmax(kStepMinS, std::fmin(kStepS, 2.0f * lead_max / speed)) : kStepS;
    Vec3 lead = v * (0.5f * st.step_s);
    if (horizontal(lead) > lead_max) lead = lead * (lead_max / horizontal(lead));

    const Quat yaw = math::quat_yaw(pelvis_yaw);
    for (int s = 0; s < 2; s++) {
        // The reference stance: the ankle under the Root, turned with the pelvis.
        Vec3 rest = rig.ref_model_t[bone::kFoot[s]] - rig.ref_model_t[bone::kRoot];
        rest.y = 0.0f;
        st.spot[s] = on_ground(root + rotate(yaw, rest), ground_ankle[s]);
        st.yaw[s] = pelvis_yaw;
        if (fresh) {
            plant.foot[s] = FootPlant{};
            plant_at(in, plant.foot[s], st.spot[s], st.yaw[s], ground_ankle[s]);
            plant.foot[s].target = st.spot[s];
        }
        st.spot[s] = st.spot[s] + lead;
    }
    plant.started = true;
}

Vec3 nearest_ankle(const Rig &rig, const Inputs &in, const FootPlant &f, const Stance &st, int side,
                   float ground_ankle)
{
    const Vec3 at = desired(in, f, st, side, ground_ankle);
    if (f.mode != FootMode::kPlanted) return at;
    return toe_pivot(rig, side, at, wrap(f.lock_yaw - world_yaw(in)), kToeOffMaxDeg * kPi / 180.0f);
}

Vec3 desired(const Inputs &in, const FootPlant &f, const Stance &st, int side, float ground_ankle)
{
    if (f.mode == FootMode::kPlanted) return on_ground(to_model(in, f.lock), ground_ankle);
    const Vec3 from = on_ground(to_model(in, f.step_from), ground_ankle);
    const float e = smoothstep(std::fmin(1.0f, f.step_u));  // no jolt at either end
    Vec3 t = from + (st.spot[side] - from) * e;
    t.y += f.step_from_lift * (1.0f - e);                   // from the toe-off's lifted ankle
    return t;
}

void decide(const Rig &rig, const Inputs &in, Plant &plant, Stance &st, const float ground_ankle[2],
            const Vec3 hip[2], const float reach[2], const float leg_length[2], StepWhy began[2])
{
    const float most_pitch = kToeOffMaxDeg * kPi / 180.0f;
    // The motion's direction (model space), while moving.
    const Vec3 v = rotate(conj(in.world_q), plant.velocity);
    const float speed = horizontal(v);
    const bool moving = speed > kMovingSpeed;
    const Vec3 dir = moving ? v * (1.0f / speed) : Vec3{};
    auto flat_at = [&](int s) { return on_ground(to_model(in, plant.foot[s].lock), ground_ankle[s]); };
    auto model_yaw = [&](int s) { return wrap(plant.foot[s].lock_yaw - world_yaw(in)); };
    auto reaches = [&](int s, Vec3 at, float p) {
        return length(toe_pivot(rig, s, at, model_yaw(s), p) - hip[s]) <= reach[s] + 1e-4f;
    };

    for (int s = 0; s < 2; s++) {
        // The spot pulled toward the hip until the leg reaches it: the
        // character stands with nearly straight legs (the eyes are the HMD's),
        // so a spot led ahead may be past the leg's reach on the floor.
        const float dy = hip[s].y - st.spot[s].y;
        const float most = kSpotReach * reach[s];
        const float budget = std::sqrt(std::fmax(0.0f, most * most - dy * dy));
        const Vec3 o = {st.spot[s].x - hip[s].x, 0.0f, st.spot[s].z - hip[s].z};
        const float h = horizontal(o);
        if (h > budget) st.spot[s] = Vec3{hip[s].x, st.spot[s].y, hip[s].z} + o * (budget / h);
    }

    // Each planted foot's reason to step, and how urgent it is (its distance
    // and turn past the thresholds, in units of them).
    float urgency[2] = {};
    StepWhy why[2] = {};
    for (int s = 0; s < 2; s++) {
        began[s] = StepWhy::kNone;
        FootPlant &f = plant.foot[s];
        if (f.mode != FootMode::kPlanted) continue;
        const Vec3 at = flat_at(s);
        // Toe-off: the smallest heel lift that brings the ankle into reach
        // (bisection; the lift raises the ankle toward a hip above and ahead
        // of the toe). Out of reach even at the most, the foot steps.
        bool out_of_reach = false;
        if (reaches(s, at, 0.0f)) {
            f.pitch = 0.0f;
        } else if (reaches(s, at, most_pitch)) {
            float lo = 0.0f, hi = most_pitch;
            for (int i = 0; i < 16; i++) (reaches(s, at, 0.5f * (lo + hi)) ? hi : lo) = 0.5f * (lo + hi);
            f.pitch = hi;
        } else {
            f.pitch = most_pitch;
            out_of_reach = length(toe_pivot(rig, s, at, model_yaw(s), most_pitch) - hip[s]) >
                           length(st.spot[s] - hip[s]) + kReachGain;
        }
        // A step ends at the spot even when the leg can't reach the ground
        // there (the eyes above what the straight body spans): under the hip
        // is the nearest the foot can be, and a foot left behind drags.
        // The distance from the spot; while moving, trailing behind it is the
        // stance, not an error (the toe-off and the reach end it).
        Vec3 err = at - st.spot[s];
        err.y = 0.0f;
        if (moving) err = err + dir * std::fmax(0.0f, -dot(err, dir));
        const float dist = horizontal(err) / (kStepDist * leg_length[s]);
        const float turn = std::fabs(wrap(model_yaw(s) - st.yaw[s])) * (180.0f / kPi) / kStepTurnDeg;
        if (out_of_reach) {
            why[s] = StepWhy::kReach;
        } else if (dist > 1.0f) {
            why[s] = StepWhy::kDistance;
        } else if (turn > 1.0f) {
            why[s] = StepWhy::kTurn;
        }
        urgency[s] = std::fmax(dist, turn);
    }
    // Out of reach steps at once; otherwise one foot at a time, the more
    // urgent first, and only while the other stands.
    int pick = -1;
    for (int s = 0; s < 2; s++) {
        if (why[s] == StepWhy::kNone) continue;
        if (why[s] == StepWhy::kReach) {
            began[s] = StepWhy::kReach;
            continue;
        }
        if (plant.foot[1 - s].mode != FootMode::kPlanted) continue;
        if (pick < 0 || urgency[s] > urgency[pick]) pick = s;
    }
    if (pick >= 0 && began[1 - pick] == StepWhy::kNone) began[pick] = why[pick];

    for (int s = 0; s < 2; s++) {
        if (began[s] == StepWhy::kNone) continue;
        FootPlant &f = plant.foot[s];
        const Vec3 at = flat_at(s);
        // The step's duration: the stance's, shortened while moving to fit
        // the other foot's remaining stance: how much farther it can trail
        // (heel lifted to the most) before the leg can't reach it.
        float step_s = st.step_s;
        const FootPlant &o = plant.foot[1 - s];
        if (moving && o.mode == FootMode::kPlanted) {
            const Vec3 o_at = flat_at(1 - s);
            float lo = 0.0f, hi = 2.0f * leg_length[1 - s];
            if (!reaches(1 - s, o_at, most_pitch)) {
                hi = 0.0f;
            } else {
                for (int i = 0; i < 16; i++) {
                    const float x = 0.5f * (lo + hi);
                    (reaches(1 - s, o_at - dir * x, most_pitch) ? lo : hi) = x;
                }
            }
            step_s = std::fmin(step_s, kSwingShare * lo / speed);
        }
        f.step_s = std::fmax(kStepMinS, step_s);
        f.mode = FootMode::kStep;
        f.step_from = f.lock;
        f.step_from_yaw = f.lock_yaw;
        f.step_from_pitch = f.pitch;
        f.step_from_lift = toe_pivot(rig, s, at, model_yaw(s), f.pitch).y - at.y;
        f.pitch = 0.0f;
        f.step_u = 0.0f;
        const float arc = 0.5f * horizontal(st.spot[s] - at);
        f.step_arc = std::fmax(kArcMin, std::fmin(kArcMax * leg_length[s], arc));
    }
}

Vec3 advance(const Rig &rig, const Inputs &in, FootPlant &f, const Stance &st, int side, float ground_ankle,
             float *yaw, float *pitch)
{
    const float dt = std::fmax(0.0f, in.dt);
    if (f.mode == FootMode::kStep) {
        f.step_u += f.step_s > 0.0f ? dt / f.step_s : 1.0f;
        if (f.step_u >= 1.0f) plant_at(in, f, st.spot[side], st.yaw[side], ground_ankle);  // where the step ends
    }
    Vec3 t = desired(in, f, st, side, ground_ankle);
    if (f.mode == FootMode::kStep) {
        t.y += f.step_arc * std::sin(kPi * f.step_u);
        const float from = wrap(f.step_from_yaw - world_yaw(in));
        const float e = smoothstep(f.step_u);
        *yaw = wrap(from + wrap(st.yaw[side] - from) * e);
        *pitch = f.step_from_pitch * (1.0f - e);
    } else {
        *yaw = wrap(f.lock_yaw - world_yaw(in));
        *pitch = f.pitch;
        t = toe_pivot(rig, side, t, *yaw, f.pitch);
    }
    f.target = t;
    return t;
}

float settle(const Inputs &in, FootPlant &f, Vec3 ankle)
{
    const Vec3 w = to_world(in, ankle);
    const bool settled = f.mode == FootMode::kPlanted && f.pitch == 0.0f;  // flat (the toe-off moves the ankle)
    const float slide = settled && f.settled ? horizontal(w - f.ankle_world) : 0.0f;
    f.settled = settled;
    f.ankle_world = w;
    return slide;
}

}  // namespace mc2vr::body_retarget::foot_plant
