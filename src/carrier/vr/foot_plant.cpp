// Procedural stepping and the gait cycle — see foot_plant.hpp.

#include "vr/foot_plant.hpp"

#include <cmath>

namespace mc2vr::body_retarget::foot_plant {

using math::conj;
using math::dot;
using math::length;
using math::rotate;

namespace {

constexpr float kPi = 3.14159265358979f;

// ---- the stepper (standing, shuffling, turning) ---------------------------------------------

// A planted foot steps when farther than this from its spot (x leg length,
// about 13 cm for the character): above the pelvis's standing sway, below a
// deliberate shift of the weight. Moving (above kMovingSpeed) it is scaled by
// kStepDistMoving: speed lowers the threshold, as Dead and Buried's velocity
// lowers its balance threshold (docs/body_gait.md).
constexpr float kStepDist = 0.15f;
constexpr float kStepDistMoving = 0.5f;
// ... or turned this far from the pelvis (snap turns are 30-45°).
constexpr float kStepTurnDeg = 40.0f;
// A step's duration: a normal gait's swing phase at walking speed.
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
// Moving, for the stepper's rules: the pelvis's horizontal speed above this
// (m/s; well above its standing sway).
constexpr float kMovingSpeed = 0.2f;
// Toe-off: a planted foot the leg can't reach lifts its heel, pivoting about
// its toe (the ball of the foot) up to this angle. Dead and Buried anchors
// the toes for the same reason: the foot rises before it must step.
constexpr float kToeOffMaxDeg = 45.0f;
// The foot's other rocker: a foot ahead of the hip rolls onto its heel, the
// toes rising (the heel rocker of a landing foot, and of the foot trailing in
// front when backpedalling), up to this angle. The heel's contact point is
// on the ground behind the ankle by kHeelBack of the toe joint's horizontal
// distance (the skeleton has no heel bone).
constexpr float kHeelRockMaxDeg = 25.0f;
constexpr float kHeelBack = 0.35f;
// A foot the leg can't reach steps only when that brings it this much closer
// to the hip (m): with the legs short of the ground even under the hip, a
// foot already there stays instead of stepping every frame.
constexpr float kReachGain = 0.02f;
// A landing never crosses the other foot: it stays this far (m) on its own
// side of it, across the pelvis's facing (Dead and Buried's check).
constexpr float kMinFootGap = 0.05f;
// The landing contact: late in a swing the foot rolls toward the side facing
// its motion by up to this much (forward: the toes up, the heel strikes
// first; backward: the heel up, the forefoot first; sideways: flat), flat
// again at contact.
constexpr float kStrikeDeg = 8.0f;

// ---- the gait cycle (moving) ----------------------------------------------------------------

// On above kGaitEnter (m/s, the pelvis's smoothed speed), off below kGaitExit.
constexpr float kGaitEnter = 0.5f;
constexpr float kGaitExit = 0.3f;
// The duty factor (the share of a cycle a foot stands): human walking about
// 0.6, running under 0.5 (a flight phase); between kDutyWalkV and kDutyRunV
// it goes linearly from one to the other.
constexpr float kDutyWalk = 0.62f, kDutyRun = 0.40f;
constexpr float kDutyWalkV = 1.0f, kDutyRunV = 3.0f;
// The stride is the body's: the hip's travel over a standing foot is at
// most kStanceUse of what the legs reach on the floor at the planned hip (the
// front of the flat reach, the heel lifted behind). The cycle frequency (Hz;
// two steps per cycle): human cadence for the speed (about 1 Hz at 1.2 m/s,
// 1.6 Hz running), raised until that stance travel carries the speed, at most
// kCycleMaxHz; smoothed over kCycleTau. Ground speed past what the stride
// carries at that cadence is the stance feet's slip (stride warping).
constexpr float kCycleBaseHz = 0.55f, kCyclePerMps = 0.35f;
constexpr float kCycleMinHz = 0.85f, kCycleHumanMaxHz = 1.6f, kCycleMaxHz = 2.6f;
constexpr float kStanceUse = 0.9f;
// The cadence for the speed is a forward gait's. Off the facing, people take
// shorter, quicker steps: sideways (a roll lengthens the reach along the
// foot, not across it) and backward (the lower leg can't swing far back, and
// the push-off is the foot in front of the body). The cadence is raised by
// kCycleSideways · sideways² + kCycleBackward · backward², the components of
// the motion's direction across and against the facing.
constexpr float kCycleSideways = 0.6f;
constexpr float kCycleBackward = 0.8f;
constexpr float kCycleTau = 0.2f;
// The gait's step width: the feet land closer to the midline than they stand
// (human step width about 0.1 m walking, narrower running): the rest
// stance's half-width scaled by kGaitWidthWalk up to kDutyWalkV, by
// kGaitWidthRun from kDutyRunV, linear between.
constexpr float kGaitWidthWalk = 0.55f, kGaitWidthRun = 0.35f;
// A swing's arc: kArcBase + kArcPerMps · speed, x leg length, at most kArcTop.
constexpr float kArcBase = 0.07f, kArcPerMps = 0.025f, kArcTop = 0.18f;

Vec3 to_world(const Inputs &in, Vec3 p) { return in.world_t + rotate(in.world_q, p); }
Vec3 to_model(const Inputs &in, Vec3 p) { return rotate(conj(in.world_q), p - in.world_t); }

float horizontal(Vec3 v) { return std::sqrt(v.x * v.x + v.z * v.z); }
Vec3 on_ground(Vec3 p, float ground_ankle) { return {p.x, ground_ankle, p.z}; }
float smoothstep(float u) { return u * u * (3.0f - 2.0f * u); }
float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
float wrap01(float p) { return p - std::floor(p); }

// The world's yaw over model space (the character stands upright).
float world_yaw(const Inputs &in) { return yaw_angle(in.world_q); }

Quat axis_angle(Vec3 unit_axis, float a)
{
    const float h = std::sin(0.5f * a);
    return {unit_axis.x * h, unit_axis.y * h, unit_axis.z * h, std::cos(0.5f * a)};
}

// The ankle of a flat foot at `at` (model) rolled by pitch about the foot's
// lateral axis (up x forward): positive lifts the heel, pivoting about the
// toe joint (the reference toe offset turned to the yaw: the forefoot
// rocker); negative lifts the toes, pivoting about the heel's contact (the
// heel rocker).
Vec3 rocker_pivot(const Rig &rig, int side, Vec3 at, float yaw, float pitch)
{
    if (pitch == 0.0f) return at;
    const Quat y = math::quat_yaw(yaw);
    const Vec3 toe = rig.ref_model_t[rig.bone.toe[side]] - rig.ref_model_t[rig.bone.foot[side]];
    const Vec3 axis = rotate(y, Vec3{1, 0, 0});
    const Vec3 pivot =
        pitch > 0.0f ? at + rotate(y, toe)
                     : at + rotate(y, Vec3{0.0f, -rig.ankle_h[side], -kHeelBack * horizontal(toe)});
    return pivot + rotate(axis_angle(axis, pitch), at - pivot);
}

// The most a foot at `at` rolls toward a hip: onto its heel when ahead of the
// hip along the foot, onto its toes otherwise (signed, radians).
float most_roll(Vec3 at, float yaw, Vec3 hip)
{
    const Vec3 fwd = rotate(math::quat_yaw(yaw), Vec3{0, 0, 1});
    return dot(at - hip, fwd) > 0.0f ? -kHeelRockMaxDeg * kPi / 180.0f : kToeOffMaxDeg * kPi / 180.0f;
}

void plant_at(const Inputs &in, FootPlant &f, Vec3 model_point, float model_yaw, float ground_ankle)
{
    f.mode = FootMode::kPlanted;
    f.pitch = 0.0f;
    f.phase_driven = false;
    f.lock = to_world(in, on_ground(model_point, ground_ankle));
    f.lock_yaw = wrap(model_yaw + world_yaw(in));
}

float model_yaw_of(const Inputs &in, const FootPlant &f) { return wrap(f.lock_yaw - world_yaw(in)); }
Vec3 flat_at(const Inputs &in, const FootPlant &f, float ground_ankle) { return on_ground(to_model(in, f.lock), ground_ankle); }

// The ankle reaches the hip (within the leg's reach) with the foot rolled by p.
bool reaches(const Rig &rig, int side, Vec3 at, float yaw, float p, Vec3 hip, float reach)
{
    return length(rocker_pivot(rig, side, at, yaw, p) - hip) <= reach + 1e-4f;
}

// A planted foot's roll: the smallest roll toward the hip (bisection; onto
// the toes behind it, the toe-off, onto the heel ahead of it) that brings it
// into reach; false when even the most doesn't (the roll then at the most).
bool roll(const Rig &rig, const Inputs &in, FootPlant &f, int side, float ground_ankle, Vec3 hip, float reach)
{
    const Vec3 at = flat_at(in, f, ground_ankle);
    const float yaw = model_yaw_of(in, f);
    if (reaches(rig, side, at, yaw, 0.0f, hip, reach)) {
        f.pitch = 0.0f;
        return true;
    }
    const float most = most_roll(at, yaw, hip);
    if (!reaches(rig, side, at, yaw, most, hip, reach)) {
        f.pitch = most;
        return false;
    }
    float lo = 0.0f, hi = most;
    for (int i = 0; i < 16; i++) (reaches(rig, side, at, yaw, 0.5f * (lo + hi), hip, reach) ? hi : lo) = 0.5f * (lo + hi);
    f.pitch = hi;
    return true;
}

// Keeps a landing (model) on its own side of the other foot, across the
// facing yaw: the left foot (side 0, +X = left) at least kMinFootGap left of
// the other, the right one right of it. True when it moved the landing.
bool keep_own_side(Vec3 &land, int side, Vec3 other, float yaw)
{
    const Vec3 lateral = rotate(math::quat_yaw(yaw), Vec3{1, 0, 0});
    const float sign = side == 0 ? 1.0f : -1.0f;
    const float gap = sign * dot(land - other, lateral);
    if (gap >= kMinFootGap) return false;
    land = land + lateral * (sign * (kMinFootGap - gap));
    return true;
}

// The other foot's place this frame (model): its lock, or where its step is.
Vec3 other_place(const Inputs &in, const FootPlant &o, float ground_ankle)
{
    return o.mode == FootMode::kPlanted ? flat_at(in, o, ground_ankle) : o.target;
}

// Begins a step from a planted foot's lock (and its roll), toward `toward`
// (model; the step's direction sets the landing contact's roll).
void lift(const Rig &rig, const Inputs &in, FootPlant &f, int side, float ground_ankle, float step_s, float arc,
          bool phase_driven, Vec3 toward)
{
    const Vec3 at = flat_at(in, f, ground_ankle);
    Vec3 d = {toward.x - at.x, 0.0f, toward.z - at.z};
    const float len = horizontal(d);
    const Vec3 fwd = rotate(math::quat_yaw(model_yaw_of(in, f)), Vec3{0, 0, 1});
    f.strike = len > 1e-3f ? -dot(d, fwd) / len : 0.0f;  // forward: -1 (toes up)
    // The step starts where the rolled ankle is: a heel lifted about the toe
    // moves the ankle forward as well as up (starting from the flat lock,
    // the target jumped back by up to ~5 cm at every lift-off, out of reach).
    const Vec3 rolled = rocker_pivot(rig, side, at, model_yaw_of(in, f), f.pitch);
    f.mode = FootMode::kStep;
    f.step_from = to_world(in, on_ground(rolled, ground_ankle));
    f.step_from_yaw = f.lock_yaw;
    f.step_from_pitch = f.pitch;
    f.step_from_lift = rolled.y - at.y;
    f.pitch = 0.0f;
    f.step_u = 0.0f;
    f.step_s = step_s;
    f.step_arc = arc;
    f.phase_driven = phase_driven;
}

float duty_for(float speed)
{
    return kDutyWalk + (kDutyRun - kDutyWalk) * clampf((speed - kDutyWalkV) / (kDutyRunV - kDutyWalkV), 0.0f, 1.0f);
}

// How far the hip can travel over a flat planted foot (m, along the motion):
// from the front of the reach on the floor (*front) to the trailing side's
// reach with the foot rolled to the most toward the hip (onto the toes when
// it trails behind the facing, onto the heel when it trails in front:
// backpedalling).
float stance_travel(const Rig &rig, Vec3 hip, float reach, float ground_ankle, Vec3 dir, float yaw, int side,
                    float *front)
{
    const float dy = hip.y - ground_ankle;
    const float flat = kSpotReach * reach;
    *front = std::sqrt(std::fmax(0.0f, flat * flat - dy * dy));
    const Vec3 under = {hip.x, ground_ankle, hip.z};
    const float most = most_roll(under - dir, yaw, under);
    if (!reaches(rig, side, under, yaw, most, hip, reach)) return *front;
    float lo = 0.0f, hi = 2.0f * reach;
    for (int i = 0; i < 16; i++) {
        const float x = 0.5f * (lo + hi);
        (reaches(rig, side, under - dir * x, yaw, most, hip, reach) ? lo : hi) = x;
    }
    return *front + lo;
}

// ---- the gait cycle -------------------------------------------------------------------------

// Did the phase pass `edge` going from a to b (both 0..1, one step forward)?
bool passed(float a, float b, float edge)
{
    if (b >= a) return a < edge && edge <= b;
    return a < edge || edge <= b;  // wrapped through 1
}

void gait_enter(const Inputs &in, Plant &plant, const Vec3 hip[2], Vec3 dir, float duty, const float ground_ankle[2])
{
    // A foot in a stepper step (moving off again before a step ended) is in
    // its swing: the phase puts it at its progress through the swing window
    // and the cycle takes the step over (its progress, its landing). Both
    // feet down, the one farther behind along the motion lifts first: its
    // phase starts just short of its lift-off.
    for (int s = 0; s < 2; s++) {
        FootPlant &f = plant.foot[s];
        if (f.mode != FootMode::kStep) continue;
        f.phase_driven = true;
        plant.phase = wrap01(duty + (1.0f - duty) * clampf(f.step_u, 0.0f, 1.0f) - 0.5f * (float)s);
        plant.gait = true;
        return;
    }
    float behind[2];
    for (int s = 0; s < 2; s++) behind[s] = -dot(flat_at(in, plant.foot[s], ground_ankle[s]) - hip[s], dir);
    const int first = behind[1] > behind[0] ? 1 : 0;
    plant.phase = wrap01(duty - 1e-4f - 0.5f * (float)first);
    plant.gait = true;
}

void gait_exit(Plant &plant, float swing_s)
{
    // Swings in flight finish as stepper steps (to the stepper's spot, over
    // the rest of their swing time); the stepper takes over from there.
    for (FootPlant &f : plant.foot) {
        if (f.mode == FootMode::kStep && f.phase_driven) {
            f.phase_driven = false;
            f.step_s = std::fmax(kStepMinS, swing_s);
        }
    }
    plant.gait = false;
}

// One frame of the cycle: the phase, the lift-offs and touchdowns it passes,
// the swings' progress and landings, the stance feet's toe-off.
void gait_update(const Rig &rig, const Inputs &in, Plant &plant, Stance &st, const float ground_ankle[2],
                 const Vec3 hip[2], const float reach[2], const float leg_length[2], Vec3 v, float speed,
                 StepWhy began[2], Output *out)
{
    const float dt = std::fmax(0.0f, in.dt);
    const Vec3 dir = speed > 1e-4f ? v * (1.0f / speed) : Vec3{};
    const float duty = duty_for(speed);
    float front = 0.0f;
    const float carry = kStanceUse * stance_travel(rig, hip[0], reach[0], ground_ankle[0], dir, st.yaw[0], 0, &front);
    const Quat facing = math::quat_yaw(st.yaw[0]);
    const float sideways = std::fabs(dot(dir, rotate(facing, Vec3{1, 0, 0})));
    const float backward = std::fmax(0.0f, -dot(dir, rotate(facing, Vec3{0, 0, 1})));
    float hz = clampf(kCycleBaseHz + kCyclePerMps * speed, kCycleMinHz, kCycleHumanMaxHz) *
               (1.0f + kCycleSideways * sideways * sideways + kCycleBackward * backward * backward);
    if (carry > 1e-3f) hz = std::fmax(hz, speed * duty / carry);
    hz = std::fmin(hz, kCycleMaxHz);
    plant.cycle_hz =
        plant.cycle_hz > 0.0f ? plant.cycle_hz + (hz - plant.cycle_hz) * (1.0f - std::exp(-dt / kCycleTau)) : hz;
    const float period = 1.0f / plant.cycle_hz;
    const float swing_s = (1.0f - duty) * period;
    // Stride warping: at this cadence the ground speed asks the hip to travel
    // `demand` over each standing foot; the legs carry `stride`; the rest
    // moves the ground under the feet along the motion (the slip, m/s): the
    // standing feet, and the places the swings leave from and land on, so
    // the whole cycle sees the carried speed. It follows from the stride's
    // infeasibility alone: 0 wherever the legs carry the speed (room-scale
    // walking, slow stick motion), growing with the speed past that, so it
    // has no switch.
    const float demand = speed * duty * period;
    const float stride = std::fmin(demand, carry);
    const float slip = std::fmax(0.0f, speed - stride / (duty * period));
    const float arc = clampf(kArcBase + kArcPerMps * speed, kArcBase, kArcTop);
    const float width = kGaitWidthWalk + (kGaitWidthRun - kGaitWidthWalk) *
                                             clampf((speed - kDutyWalkV) / (kDutyRunV - kDutyWalkV), 0.0f, 1.0f);

    const float old = plant.phase;
    plant.phase = wrap01(old + plant.cycle_hz * dt);
    for (int s = 0; s < 2; s++) {
        FootPlant &f = plant.foot[s];
        const float a = wrap01(old + 0.5f * (float)s), b = wrap01(plant.phase + 0.5f * (float)s);
        // The landing: the rest place when the swing ends (the body moves on
        // over the warped ground for the swing's remaining time), led by half
        // the stride, at most the front of the reach on the floor; on its own
        // side of the other foot.
        const float remaining = (b >= duty ? 1.0f - b : 0.0f) * period;
        const float lead = std::fmin(0.5f * stride, front);
        const Vec3 mid = (st.rest[0] + st.rest[1]) * 0.5f;
        Vec3 land = mid + (st.rest[s] - mid) * width + dir * ((speed - slip) * remaining + lead);
        land.y = ground_ankle[s];
        if (keep_own_side(land, s, other_place(in, plant.foot[1 - s], ground_ankle[1 - s]), st.yaw[s])) {
            out->crossing_fixed[s] = true;
        }
        if (f.mode == FootMode::kStep && f.phase_driven && passed(a, b, 0.0f)) {
            plant_at(in, f, land, st.yaw[s], ground_ankle[s]);  // touchdown
        }
        // Lift-off: a standing foot inside its swing window (not only one
        // passing its start: speeding up shrinks the duty factor, which can
        // move the start behind a standing foot's phase).
        if (f.mode == FootMode::kPlanted && b >= duty) {
            lift(rig, in, f, s, ground_ankle[s], swing_s, arc * leg_length[s], true, land);
            began[s] = StepWhy::kGait;
        }
        if (f.mode == FootMode::kStep && f.phase_driven) {
            if (slip > 0.0f) f.step_from = to_world(in, to_model(in, f.step_from) + dir * (slip * dt));
            // Never backward (slowing down grows the duty factor, which can
            // move the swing's start ahead of its phase).
            f.step_u = std::fmax(f.step_u, clampf((b - duty) / (1.0f - duty), 0.0f, 1.0f));
            st.spot[s] = land;
        } else if (f.mode == FootMode::kPlanted) {
            // Stance: the foot slips along the motion by the speed the stride
            // doesn't carry, and rolls as the body passes (onto its toes
            // behind the hip, onto its heel ahead of it). A foot still out of
            // reach at the most (a transient: the cadence's smoothing behind a
            // change of speed or direction) slides toward the hip, rather than
            // the other foot leaving early.
            if (slip > 0.0f) f.lock = to_world(in, flat_at(in, f, ground_ankle[s]) + dir * (slip * dt));
            if (!roll(rig, in, f, s, ground_ankle[s], hip[s], reach[s])) {
                const Vec3 at = flat_at(in, f, ground_ankle[s]);
                const Vec3 under = {hip[s].x, ground_ankle[s], hip[s].z};
                float lo = 0.0f, hi = 1.0f;
                for (int i = 0; i < 16; i++) {
                    const float m = 0.5f * (lo + hi);
                    (reaches(rig, s, at + (under - at) * m, model_yaw_of(in, f), f.pitch, hip[s], reach[s]) ? hi : lo) =
                        m;
                }
                f.lock = to_world(in, at + (under - at) * hi);
            }
        }
        // (A stepper step still under way when the cycle began ends at the
        // stepper's spot, through advance().)
    }
    out->gait = true;
    out->cycle_hz = plant.cycle_hz;
    out->duty = duty;
    out->stance_carry = carry;
    out->stance_demand = demand;
    out->slip = slip;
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
        plant.gait = false;
        plant.cycle_hz = 0.0f;
    } else if (dt > 0.0f) {
        const Vec3 d = root_world - plant.root_world;
        const Vec3 v = {d.x / dt, 0.0f, d.z / dt};
        plant.velocity = plant.velocity + (v - plant.velocity) * (1.0f - std::exp(-dt / kVelocityTau));
    }
    plant.root_world = root_world;

    // The stepper's lead, in model space: the velocity over half a step, at
    // most kLeadMax (decide() pulls it into reach).
    const float leg = rig.thigh_len[0] + rig.shin_len[0];
    const Vec3 v = rotate(conj(in.world_q), plant.velocity);
    const float lead_max = kLeadMax * leg;
    st.step_s = kStepS;
    Vec3 lead = v * (0.5f * st.step_s);
    if (horizontal(lead) > lead_max) lead = lead * (lead_max / horizontal(lead));

    const Quat yaw = math::quat_yaw(pelvis_yaw);
    for (int s = 0; s < 2; s++) {
        // The rest stance: the ankle under the hip joint across (people stand
        // with their ankles about under their hips; the reference pose is a
        // bind pose, its legs spread), at the reference foot's place fore and
        // aft; turned with the pelvis.
        const Vec3 root_ref = rig.ref_model_t[rig.bone.root];
        const Vec3 rest = {rig.ref_model_t[rig.bone.thigh[s]].x - root_ref.x, 0.0f,
                           rig.ref_model_t[rig.bone.foot[s]].z - root_ref.z};
        st.rest[s] = on_ground(root + rotate(yaw, rest), ground_ankle[s]);
        st.yaw[s] = pelvis_yaw;
        if (fresh) {
            plant.foot[s] = FootPlant{};
            plant_at(in, plant.foot[s], st.rest[s], st.yaw[s], ground_ankle[s]);
            plant.foot[s].target = st.rest[s];
        }
        st.spot[s] = st.rest[s] + lead;
    }
    plant.started = true;
}

Vec3 nearest_ankle(const Rig &rig, const Inputs &in, const FootPlant &f, const Stance &st, int side,
                   float ground_ankle, Vec3 hip)
{
    const Vec3 at = desired(in, f, st, side, ground_ankle);
    if (f.mode != FootMode::kPlanted) return at;
    const float yaw = model_yaw_of(in, f);
    return rocker_pivot(rig, side, at, yaw, most_roll(at, yaw, hip));
}

Vec3 desired(const Inputs &in, const FootPlant &f, const Stance &st, int side, float ground_ankle)
{
    if (f.mode == FootMode::kPlanted) return flat_at(in, f, ground_ankle);
    const Vec3 from = on_ground(to_model(in, f.step_from), ground_ankle);
    const float e = smoothstep(std::fmin(1.0f, f.step_u));  // no jolt at either end
    Vec3 t = from + (st.spot[side] - from) * e;
    t.y += f.step_from_lift * (1.0f - e);                   // from the toe-off's lifted ankle
    return t;
}

void decide(const Rig &rig, const Inputs &in, Plant &plant, Stance &st, const float ground_ankle[2],
            const Vec3 hip[2], const float reach[2], const float leg_length[2], StepWhy began[2], Output *out)
{
    const Vec3 v = rotate(conj(in.world_q), plant.velocity);
    const float speed = horizontal(v);
    const bool moving = speed > kMovingSpeed;
    const Vec3 dir = moving ? v * (1.0f / speed) : Vec3{};
    for (int s = 0; s < 2; s++) {
        began[s] = StepWhy::kNone;
        out->crossing_fixed[s] = false;
    }
    out->gait = false;
    out->cycle_hz = 0.0f;
    out->duty = 0.0f;
    out->stance_carry = out->stance_demand = out->slip = 0.0f;

    // The mode: the cycle while moving faster than a walk's start (entered
    // with a foot down; a step in flight becomes the cycle's swing), the
    // stepper otherwise.
    if (!plant.gait && speed > kGaitEnter &&
        (plant.foot[0].mode == FootMode::kPlanted || plant.foot[1].mode == FootMode::kPlanted)) {
        gait_enter(in, plant, hip, dir, duty_for(speed), ground_ankle);
    } else if (plant.gait && speed < kGaitExit) {
        const float period = plant.cycle_hz > 0.0f ? 1.0f / plant.cycle_hz : kStepS;
        gait_exit(plant, (1.0f - duty_for(speed)) * period);
    }
    if (plant.gait) {
        gait_update(rig, in, plant, st, ground_ankle, hip, reach, leg_length, v, speed, began, out);
        return;
    }

    for (int s = 0; s < 2; s++) {
        // The spot pulled toward the hip until the leg reaches it: the
        // character stands with nearly straight legs (the eyes are the HMD's),
        // so a spot led ahead may be past the leg's reach on the floor; and on
        // its own side of the other foot.
        const float dy = hip[s].y - st.spot[s].y;
        const float most = kSpotReach * reach[s];
        const float budget = std::sqrt(std::fmax(0.0f, most * most - dy * dy));
        const Vec3 o = {st.spot[s].x - hip[s].x, 0.0f, st.spot[s].z - hip[s].z};
        const float h = horizontal(o);
        if (h > budget) st.spot[s] = Vec3{hip[s].x, st.spot[s].y, hip[s].z} + o * (budget / h);
        if (plant.foot[s].mode == FootMode::kPlanted &&
            keep_own_side(st.spot[s], s, other_place(in, plant.foot[1 - s], ground_ankle[1 - s]), st.yaw[s])) {
            out->crossing_fixed[s] = true;
        }
    }

    // Each planted foot's reason to step, and how urgent it is (its distance
    // and turn past the thresholds, in units of them).
    float urgency[2] = {};
    StepWhy why[2] = {};
    const float dist_scale = moving ? kStepDistMoving : 1.0f;
    for (int s = 0; s < 2; s++) {
        FootPlant &f = plant.foot[s];
        if (f.mode != FootMode::kPlanted) continue;
        const Vec3 at = flat_at(in, f, ground_ankle[s]);
        bool out_of_reach = false;
        if (!roll(rig, in, f, s, ground_ankle[s], hip[s], reach[s])) {
            out_of_reach = length(rocker_pivot(rig, s, at, model_yaw_of(in, f), f.pitch) - hip[s]) >
                           length(st.spot[s] - hip[s]) + kReachGain;
        }
        // The distance from the spot; while moving, trailing behind it is the
        // stance, not an error (the toe-off and the reach end it).
        Vec3 err = at - st.spot[s];
        err.y = 0.0f;
        if (moving) err = err + dir * std::fmax(0.0f, -dot(err, dir));
        const float dist = horizontal(err) / (kStepDist * dist_scale * leg_length[s]);
        const float turn = std::fabs(wrap(model_yaw_of(in, f) - st.yaw[s])) * (180.0f / kPi) / kStepTurnDeg;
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
        const Vec3 at = flat_at(in, f, ground_ankle[s]);
        const float arc = std::fmax(kArcMin, std::fmin(kArcMax * leg_length[s], 0.5f * horizontal(st.spot[s] - at)));
        lift(rig, in, f, s, ground_ankle[s], st.step_s, arc, false, st.spot[s]);
    }
}

Vec3 advance(const Rig &rig, const Inputs &in, FootPlant &f, const Stance &st, int side, float ground_ankle,
             float *yaw, float *pitch)
{
    const float dt = std::fmax(0.0f, in.dt);
    if (f.mode == FootMode::kStep && !f.phase_driven) {
        f.step_u += f.step_s > 0.0f ? dt / f.step_s : 1.0f;
        if (f.step_u >= 1.0f) plant_at(in, f, st.spot[side], st.yaw[side], ground_ankle);  // where the step ends
    }
    Vec3 t = desired(in, f, st, side, ground_ankle);
    if (f.mode == FootMode::kStep) {
        const float u = std::fmin(1.0f, f.step_u);
        t.y += f.step_arc * std::sin(kPi * u);
        const float from = wrap(f.step_from_yaw - world_yaw(in));
        const float e = smoothstep(u);
        *yaw = wrap(from + wrap(st.yaw[side] - from) * e);
        // The lift-off's roll fades out; late in the swing the foot rolls
        // toward the side facing its motion (the landing contact), flat again
        // at contact.
        const float late = u > 0.4f ? std::sin(kPi * (u - 0.4f) / 0.6f) : 0.0f;
        *pitch = f.step_from_pitch * (1.0f - e) + late * f.strike * kStrikeDeg * kPi / 180.0f;
    } else {
        *yaw = model_yaw_of(in, f);
        *pitch = f.pitch;
        t = rocker_pivot(rig, side, t, *yaw, f.pitch);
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
