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
// The gait cycle's crossing rule counts the other foot by the share of this
// window (s) around a landing's touchdown it stands for.
constexpr float kCrossWindow = 0.1f;
// The landing contact: late in a swing the foot rolls toward the side facing
// its motion by up to this much (forward: the toes up, the heel strikes
// first; backward: the heel up, the forefoot first; sideways: flat), flat
// again at contact.
constexpr float kStrikeDeg = 8.0f;

// ---- the gait cycle (moving) ----------------------------------------------------------------

// On above kGaitEnter (m/s, the pelvis's smoothed speed), off below kGaitExit.
constexpr float kGaitEnter = 0.5f;
constexpr float kGaitExit = 0.3f;
constexpr float kGravity = 9.81f;
// The stride (one foot's touchdown to its next) is a human gait's for the
// speed, scaled by the character's leg: Alexander's relation for walking and
// running (Alexander 1984, across legged animals, humans included), stride /
// hip height = kStrideCoef · Fr^kStrideExp, Fr = v² / (g · hip height) the
// Froude number. For the character (straight hip 0.95 m): 1.1 m at 1 m/s,
// 1.7 at 2, 2.6 at 4, 3.3 at 6; the cadence (speed / stride, one cycle = two
// steps) 0.9, 1.2, 1.55, 1.85 Hz.
constexpr float kStrideCoef = 2.3f, kStrideExp = 0.3f;
// The gait stops lengthening at a sprint, Fr kSprintFroude (~6.1 m/s for the
// character): faster, stride and cadence hold, and the rest of the speed
// moves the ground under the feet (the slip).
constexpr float kSprintFroude = 4.0f;
// The duty factor (the share of a cycle a foot stands) by Froude number:
// kDutyWalk walking up to kWalkFr, kDutyRun running from kRunFr (duty 0.5,
// the walk-run transition, near Fr 0.5 as in humans), kDutySprint at
// kSprintFroude; linear in speed between.
constexpr float kDutyWalk = 0.62f, kDutyRun = 0.40f, kDutySprint = 0.30f;
constexpr float kWalkFr = 0.1f, kRunFr = 1.0f;
// Where the stance sits under the body: the share of the hip's travel over a
// standing foot still ahead of the hip at touchdown, the rest trailing at
// toe-off. Walking the ankle lands about as far ahead as it leaves behind;
// running, the foot lands well short of where it leaves (the body ahead of
// the foot at toe-off). kLeadWalk up to kWalkFr, kLeadRun from kRunFr.
constexpr float kLeadWalk = 0.45f, kLeadRun = 0.35f;
// The cadence for the speed is a forward gait's. Off the facing, people take
// shorter, quicker steps: sideways (a roll lengthens the reach along the
// foot, not across it) and backward (the lower leg can't swing far back, and
// the push-off is the foot in front of the body). The stride is divided and
// the cadence multiplied by 1 + kCycleSideways · sideways² + kCycleBackward ·
// backward², the components of the motion's direction across and against
// the facing. The cadence is smoothed over kCycleTau.
constexpr float kCycleSideways = 0.6f;
constexpr float kCycleBackward = 0.8f;
constexpr float kCycleTau = 0.2f;
// The cadence is at most kCycleMaxHz (a sprinter's ~5 steps/s; reached only
// off the facing, where the steps are shorter): past it the rest of the
// speed slips too.
constexpr float kCycleMaxHz = 2.5f;
// The foot's articulation over the stance, as in human gait (along the
// motion; sideways none, backward mirrored): the heel strikes with the toes
// kHeelStrikeDeg up, the foot flat by kLoadingQ of the stance (the loading
// response); the heel rises from kHeelOffQ to kPushOffDeg at toe-off. A
// planted foot rolls from there toward the hip by the least that keeps the
// leg reaching it (the rockers above). Faded in over kArticulateV0..V1 m/s
// (0 at and below the gait's entry, so the stepper's feet and the cycle's
// meet flat).
constexpr float kHeelStrikeDeg = 15.0f, kPushOffDeg = 40.0f;
constexpr float kLoadingQ = 0.25f, kHeelOffQ = 0.5f;
constexpr float kArticulateV0 = 0.5f, kArticulateV1 = 1.5f;
// A standing foot out of reach stays where the gait put it (the leg straight
// toward it: the contact error the stride costs under a standing hip), but
// no farther from the hip than kStanceSlack x the plan's farthest (lead or
// trail; a speed or direction change mid-stance): past that it slides
// toward the hip.
constexpr float kStanceSlack = 1.2f;
// The gait's step width: the feet land closer to the midline than they stand
// (human step width about 0.1 m walking, narrower running): the rest
// stance's half-width scaled by kGaitWidthWalk up to kWalkFr, by
// kGaitWidthRun from kRunFr, linear between.
constexpr float kGaitWidthWalk = 0.55f, kGaitWidthRun = 0.35f;
// A swing's arc (the base path the human swing kinematics reshape between
// its ends): kArcBase + kArcPerMps · speed, x leg length, at most kArcTop.
constexpr float kArcBase = 0.07f, kArcPerMps = 0.025f, kArcTop = 0.18f;

// ---- the swing's human kinematics -------------------------------------------------------
// Sagittal thigh angle (from the vertical, + forward) and knee flexion over
// the swing (u: 0 toe-off .. 1 foot strike), the leg's FK giving the ankle;
// the ankle's own plantar flexion turns the foot with the shank. Walking:
// Winter (1991, The Biomechanics and Motor Control of Human Gait), normative
// adult curves: the knee 35-40° at toe-off, peaking at ~62° a third into the
// swing (the heel rising behind the body), straight by the last tenth; the
// thigh from ~10° behind to ~28° ahead late in the swing. Running: Novacheck
// (1998, The biomechanics of running, Gait & Posture 7): the knee ~25° at
// toe-off, peaking near mid-swing as the thigh passes the vertical, ~90° at a
// jog, ~105° at 4 m/s, ~125° sprinting (the heel kicking up behind), and
// landing flexed ~20°; the thigh from ~20° behind to ~45° ahead (60° at a
// sprint), retracting before contact. Shapes as fractions of the peak (the
// knee) or degrees (the thigh, the ankle's plantar flexion), Catmull-Rom.
struct Key {
    float u, v;
};
constexpr Key kKneeWalk[] = {{0.0f, 0.61f}, {0.125f, 0.84f}, {0.25f, 0.97f}, {0.33f, 1.0f}, {0.5f, 0.89f},
                             {0.675f, 0.53f}, {0.825f, 0.19f}, {0.925f, 0.05f}, {1.0f, 0.05f}};
constexpr Key kKneeRun[] = {{0.0f, 0.25f}, {0.2f, 0.65f}, {0.35f, 0.92f}, {0.45f, 1.0f}, {0.6f, 0.85f},
                            {0.75f, 0.5f}, {0.9f, 0.2f}, {1.0f, 0.18f}};
constexpr Key kThighWalk[] = {{0.0f, -10.0f}, {0.25f, 8.0f}, {0.5f, 20.0f}, {0.75f, 27.0f}, {0.875f, 28.0f}, {1.0f, 25.0f}};
constexpr Key kThighRun[] = {{0.0f, -20.0f}, {0.2f, -5.0f}, {0.4f, 20.0f}, {0.6f, 38.0f},
                             {0.75f, 45.0f}, {0.9f, 40.0f}, {1.0f, 32.0f}};
constexpr Key kPlantarWalk[] = {{0.0f, 15.0f}, {0.3f, 5.0f}, {0.5f, 0.0f}, {1.0f, 0.0f}};
constexpr Key kPlantarRun[] = {{0.0f, 20.0f}, {0.3f, 5.0f}, {0.5f, 0.0f}, {1.0f, 0.0f}};
// The peak swing knee flexion: kSwingKneeWalk up to kWalkFr, kSwingKneeRun at
// kRunFr, kSwingKneeSprint at kSprintFroude (deg; linear in speed between,
// with the duty factor's blends), and the thigh's forward swing at a sprint
// over the run's (x).
constexpr float kSwingKneeWalk = 62.0f, kSwingKneeRun = 95.0f, kSwingKneeSprint = 125.0f;
constexpr float kSwingThighSprint = 1.33f;
// The human profile takes over from the base path after kSwingIn of the
// swing and hands back to it over the last kSwingOut (the lift-off and the
// touchdown stay the stance's).
constexpr float kSwingIn = 0.2f, kSwingOut = 0.25f;
// The knee's flexion range (deg; AAOS normative ~140°), and the stance knee
// flexion the curves' standing gait has (mid-stance ~15-20° walking; Winter).
constexpr float kKneeMaxDeg = 140.0f, kStanceKneeDeg = 20.0f;

// ---- direction ----------------------------------------------------------------------------
// The legs turn toward the travel direction at the hip joints, the pelvis
// keeping EgoPoser's facing (no waist twist): both femurs rotate about their
// long axes by the legs' turn (the outer leg externally, the inner one
// internally), so the swing plane, the knee's hinge and the foot follow the
// diagonal and the touchdowns land along it. At most kHipRotDeg: the hip's
// internal rotation range, the binding one of the two (AAOS normative
// internal 35°, external 45°; Greene & Heckman 1994). That reach is
// kHipRotDeg·|sin 2α| (α the travel angle from the facing): full on the
// diagonals, 0 straight sideways, where a forward turn and a backpedal are
// equally far (no side is picked: no switch). Back-diagonals turn into a
// backpedal. Faded in over kTurnV0..V1 m/s, eased over kTurnTau s.
constexpr float kHipRotDeg = 35.0f;
constexpr float kTurnV0 = 0.3f, kTurnV1 = 1.0f, kTurnTau = 0.2f;
// What stays sideways for the legs is a sidestep: each foot stays within its
// hip's frontal range under a standing hip, kAbductDeg out and kAdductDeg in
// from its hip joint (from the vertical; the adduction keeps it on its side
// of the other leg). The stance width moves out to that range's middle, and
// the hip's lateral travel over a standing foot is at most the range: the
// stride across shortens (the cadence rises, then the rest slips).
constexpr float kAbductDeg = 15.0f, kAdductDeg = 5.0f;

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
// hip along the foot by more than it is beside it, onto its toes otherwise,
// beside the hip too (signed, radians). Walking, the foot passes from one to
// the other where the leg reaches it flat; strafing, the landings are beside
// the hip, where the side of 0 along the foot flipped the rocker every step.
float most_roll(Vec3 at, float yaw, Vec3 hip)
{
    const Quat y = math::quat_yaw(yaw);
    const Vec3 o = at - hip;
    const bool ahead = dot(o, rotate(y, Vec3{0, 0, 1})) > std::fabs(dot(o, rotate(y, Vec3{1, 0, 0})));
    return ahead ? -kHeelRockMaxDeg * kPi / 180.0f : kToeOffMaxDeg * kPi / 180.0f;
}

void plant_at(const Inputs &in, FootPlant &f, Vec3 model_point, float model_yaw, float ground_ankle)
{
    f.mode = FootMode::kPlanted;
    f.pitch = 0.0f;
    f.phase_driven = false;
    f.articulated = false;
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

// The roll of a foot on the ground at `at`: from `start` (flat, or the
// gait's articulation) on toward the hip (most_roll's rocker) by the least
// that brings it into reach. When no roll up to the most does (*reached
// false), the roll that brings the ankle nearest the hip. Sampled, then
// refined: off the foot's axis the distance isn't monotonic in the roll, and
// taking the most there flipped the roll by up to 25° a frame.
float least_roll(const Rig &rig, int side, Vec3 at, float yaw, float start, Vec3 hip, float reach, bool *reached)
{
    *reached = true;
    auto dist = [&](float p) { return length(rocker_pivot(rig, side, at, yaw, p) - hip); };
    if (dist(start) <= reach + 1e-4f) return start;
    const float most = most_roll(at, yaw, hip);
    constexpr int kSamples = 12;
    const float step = (most - start) / (float)kSamples;
    float best = start, best_d = dist(start);
    for (int i = 1; i <= kSamples; i++) {
        const float p = start + step * (float)i;
        const float d = dist(p);
        if (d <= reach + 1e-4f) {
            float lo = p - step, hi = p;
            for (int k = 0; k < 16; k++) (dist(0.5f * (lo + hi)) <= reach + 1e-4f ? hi : lo) = 0.5f * (lo + hi);
            return hi;
        }
        if (d < best_d) best = p, best_d = d;
    }
    *reached = false;
    // The nearest: golden-section search within a sample of the best one,
    // between start and the most.
    const float lo_end = std::fmin(start, most), hi_end = std::fmax(start, most);
    float a = clampf(best - std::fabs(step), lo_end, hi_end), b = clampf(best + std::fabs(step), lo_end, hi_end);
    constexpr float kG = 0.618034f;
    for (int k = 0; k < 14; k++) {
        const float c = b - kG * (b - a), d = a + kG * (b - a);
        if (dist(c) < dist(d)) b = d; else a = c;
    }
    return 0.5f * (a + b);
}

// A planted foot's roll from `start`; false when out of reach even rolled
// to the most.
bool roll(const Rig &rig, const Inputs &in, FootPlant &f, int side, float ground_ankle, Vec3 hip, float reach,
          float start = 0.0f)
{
    bool reached = false;
    f.pitch = least_roll(rig, side, flat_at(in, f, ground_ankle), model_yaw_of(in, f), start, hip, reach, &reached);
    return reached;
}

// The gait's articulation of a standing foot (radians, + heel lifted) at its
// stance progress q (0 touchdown .. 1 toe-off), c the motion along the foot
// (1 forward, -1 backward, 0 sideways), a the fade-in by speed.
float articulation(float q, float c, float a)
{
    const float strike = 1.0f - smoothstep(clampf(q / kLoadingQ, 0.0f, 1.0f));
    const float rise = smoothstep(clampf((q - kHeelOffQ) / (1.0f - kHeelOffQ), 0.0f, 1.0f));
    return a * c * (rise * kPushOffDeg - strike * kHeelStrikeDeg) * kPi / 180.0f;
}

// The motion along a foot at yaw (1 forward, -1 backward).
float along_foot(Vec3 dir, float yaw) { return dot(dir, rotate(math::quat_yaw(yaw), Vec3{0, 0, 1})); }

// A Catmull-Rom curve through keys (u ascending, 0..1; flat ends).
template <int N> float curve(const Key (&k)[N], float u)
{
    u = clampf(u, 0.0f, 1.0f);
    int i = 0;
    while (i < N - 2 && u > k[i + 1].u) i++;
    const float p0 = k[i > 0 ? i - 1 : i].v, p1 = k[i].v, p2 = k[i + 1].v, p3 = k[i + 2 < N ? i + 2 : i + 1].v;
    const float h = k[i + 1].u - k[i].u;
    const float h0 = i > 0 ? k[i].u - k[i - 1].u : h, h2 = i + 2 < N ? k[i + 2].u - k[i + 1].u : h;
    // Tangents per unit u (non-uniform spacing), Hermite.
    const float m1 = (p2 - p0) / (h + h0), m2 = (p3 - p1) / (h + h2);
    const float t = (u - k[i].u) / h, t2 = t * t, t3 = t2 * t;
    return (2 * t3 - 3 * t2 + 1) * p1 + (t3 - 2 * t2 + t) * h * m1 + (-2 * t3 + 3 * t2) * p2 + (t3 - t2) * h * m2;
}

// The human swing at progress u for a stance's profile: the knee flexion, the
// thigh angle (+ forward) and the ankle's plantar flexion (radians). Moving
// backward along the legs the curves run time-reversed (backward walking is
// close to forward walking reversed: Winter, Pluck & Yang 1989, J Motor
// Behavior 21); sideways the knee follows both halves (a symmetric lift) and
// the thigh has no sagittal swing (the caller keeps the base path's).
struct SwingPose {
    float knee = 0, thigh = 0, plantar = 0;
};
SwingPose human_swing_at(const FootPlant::SwingProfile &sp, float u)
{
    auto at = [&](float x) {
        SwingPose p;
        const float r = sp.run;
        p.knee = sp.knee * (curve(kKneeWalk, x) + (curve(kKneeRun, x) - curve(kKneeWalk, x)) * r);
        const float run_thigh = curve(kThighRun, x);
        const float sprint_thigh = run_thigh * (run_thigh > 0.0f ? 1.0f + (kSwingThighSprint - 1.0f) * sp.sprint : 1.0f);
        p.thigh = (curve(kThighWalk, x) + (sprint_thigh - curve(kThighWalk, x)) * r) * kPi / 180.0f;
        p.plantar = (curve(kPlantarWalk, x) + (curve(kPlantarRun, x) - curve(kPlantarWalk, x)) * r) * kPi / 180.0f;
        return p;
    };
    const SwingPose f = at(u), b = at(1.0f - u);
    const float wf = sp.fwd + 0.5f * sp.lat, wb = sp.back + 0.5f * sp.lat;
    const float sag = sp.fwd + sp.back;
    SwingPose p;
    p.knee = wf * f.knee + wb * b.knee;
    p.plantar = wf * f.plantar + wb * b.plantar;
    p.thigh = sag > 1e-4f ? (sp.fwd * f.thigh + sp.back * b.thigh) / sag : 0.0f;
    return p;
}

// The leg's sagittal geometry (thigh a, shin b, scaled by sc to its reach):
// the hip -> ankle distance at knee flexion k, the angle between the thigh
// and the hip -> ankle line, and the flexion at a distance (0 past reach).
float leg_dist(float a, float b, float sc, float k) { return sc * std::sqrt(a * a + b * b + 2.0f * a * b * std::cos(k)); }
float thigh_off(float a, float b, float k) { return std::atan2(b * std::sin(k), a + b * std::cos(k)); }
float leg_flex(float a, float b, float sc, float d)
{
    const float dd = std::fmin(d / sc, a + b);
    return std::acos(clampf((dd * dd - a * a - b * b) / (2.0f * a * b), -1.0f, 1.0f));
}
// The ankle relative to the hip for knee flexion k and thigh angle th in the
// legs' sagittal plane (fwd), z across it (lat).
Vec3 leg_fk(float a, float b, float sc, float k, float th, float z, Vec3 fwd, Vec3 lat)
{
    const float d = leg_dist(a, b, sc, k), phi = th - thigh_off(a, b, k);
    const float ds = std::sqrt(std::fmax(0.0f, d * d - z * z));
    return fwd * (ds * std::sin(phi)) + Vec3{0.0f, -ds * std::cos(phi), 0.0f} + lat * z;
}

// The human curves are a standing posture's, whose stance knee flexes up to
// kStanceKneeDeg. Crouched deeper, they ride on the posture's own flexion
// past that: the leg reaching the ground straight below a hip hip_h above
// the ankle's standing height. The knee is shifted by the excess and its
// swing compressed toward the knee's range (kKneeMaxDeg), the thigh turned
// forward as that leg's is.
SwingPose on_posture(SwingPose h, float a, float b, float sc, float hip_h)
{
    const float k_post = leg_flex(a, b, sc, std::fmax(hip_h, 0.0f));
    const float k_std = std::fmin(k_post, kStanceKneeDeg * kPi / 180.0f);
    const float shift = k_post - k_std;
    h.knee = shift + h.knee * std::fmax(0.0f, 1.0f - shift / (kKneeMaxDeg * kPi / 180.0f));
    h.thigh += thigh_off(a, b, k_post) - thigh_off(a, b, k_std);
    return h;
}

// The heel's contact point of a foot whose ankle is at `at`, at yaw, rolled
// by pitch (+ heel up), and its toe joint.
Vec3 heel_point(const Rig &rig, int side, Vec3 at, float yaw, float pitch)
{
    const Quat y = math::quat_yaw(yaw);
    const Vec3 toe = rig.ref_model_t[rig.bone.toe[side]] - rig.ref_model_t[rig.bone.foot[side]];
    const Quat r = axis_angle(rotate(y, Vec3{1, 0, 0}), pitch) * y;
    return at + rotate(r, Vec3{0.0f, -rig.ankle_h[side], -kHeelBack * horizontal(toe)});
}
Vec3 toe_point(const Rig &rig, int side, Vec3 at, float yaw, float pitch)
{
    const Quat y = math::quat_yaw(yaw);
    const Vec3 toe = rig.ref_model_t[rig.bone.toe[side]] - rig.ref_model_t[rig.bone.foot[side]];
    return at + rotate(axis_angle(rotate(y, Vec3{1, 0, 0}), pitch) * y, toe);
}

// A gait swing reshaped by the human kinematics: the base target t (the
// path between lift-off and touchdown, with its arc and rocker) as knee
// flexion and thigh angle in the legs' sagittal plane, blended toward the
// human swing's after kSwingIn and back over the last kSwingOut (the ends
// stay the stance's exactly), the thigh only for the motion along the legs;
// the across offset is the base's. The foot turns with the shank (the
// ankle's plantar flexion on top), the toes and heel kept above the floor.
Vec3 human_swing(const Rig &rig, const Stance &st, const FootPlant &f, int side, Vec3 t, Vec3 hip, float reach, float u,
                 float ground_ankle, float yaw, float *pitch, float *heel_h)
{
    const float a = rig.thigh_len[side], b = rig.shin_len[side];
    const float sc = reach / (a + b);
    const Quat ly = math::quat_yaw(st.yaw[side]);
    const Vec3 fwd = rotate(ly, Vec3{0, 0, 1}), lat = rotate(ly, Vec3{1, 0, 0});
    const Vec3 rel = t - hip;
    const float z = dot(rel, lat);
    const float k_b = leg_flex(a, b, sc, length(rel));
    const float th_b = std::atan2(dot(rel, fwd), -rel.y) + thigh_off(a, b, k_b);
    const SwingPose h = on_posture(human_swing_at(f.swing, u), a, b, sc, hip.y - ground_ankle);
    // Faded in by speed with the stance's articulation (the stepper's steps
    // and a reversal through standing keep the base path).
    const float w = f.swing.weight * smoothstep(clampf(u / kSwingIn, 0.0f, 1.0f)) *
                    smoothstep(clampf((1.0f - u) / kSwingOut, 0.0f, 1.0f));
    const float k = k_b + w * (h.knee - k_b);
    const float th = th_b + w * (f.swing.fwd + f.swing.back) * (h.thigh - th_b);
    // Out of reach (a lift-off or touchdown past the standing hip's reach)
    // the change acts on where the straight leg puts the ankle (the same
    // pose), so the knee folds as the profile takes over instead of staying
    // straight until the target comes into reach and then snapping (~55° in
    // a frame at 6 m/s).
    const float d_b = length(rel);
    const Vec3 base = w > 0.0f && d_b > reach ? hip + rel * (reach / d_b) : t;
    Vec3 out = base + (leg_fk(a, b, sc, k, th, z, fwd, lat) - leg_fk(a, b, sc, k_b, th_b, z, fwd, lat));
    const float shank = th - k;  // + forward
    const float ground = ground_ankle - rig.ankle_h[side];
    const float low_b = std::fmin(heel_point(rig, side, t, yaw, *pitch).y, toe_point(rig, side, t, yaw, *pitch).y);
    *pitch += w * (-shank + h.plantar - *pitch);
    // Not lower than the floor, nor than the base path where that is below
    // it (a contact's rocker).
    const float low = std::fmin(heel_point(rig, side, out, yaw, *pitch).y, toe_point(rig, side, out, yaw, *pitch).y);
    const float floor = std::fmin(ground, low_b);
    if (low < floor) out.y += floor - low;
    *heel_h = heel_point(rig, side, out, yaw, *pitch).y - ground;
    return out;
}

// The human swing's peak heel height above the ground (m) for a stance's
// profile, the leg under a hip hip_h above the ankle's standing height, the
// foot at the legs' yaw (diagnostic: the target the reshaped swing follows).
float human_heel_peak(const Rig &rig, const Stance &st, float hip_h, float reach)
{
    const float a = rig.thigh_len[0], b = rig.shin_len[0];
    const float sc = reach / (a + b);
    float best = 0.0f;
    for (int i = 0; i <= 20; i++) {
        const float u = (float)i / 20.0f;
        const SwingPose h = on_posture(human_swing_at(st.swing, u), a, b, sc, hip_h);
        const Vec3 rel = leg_fk(a, b, sc, h.knee, h.thigh, 0.0f, Vec3{0, 0, 1}, Vec3{1, 0, 0});
        const Vec3 at = {0.0f, hip_h + rig.ankle_h[0] + rel.y, rel.z};
        best = std::fmax(best, heel_point(rig, 0, at, 0.0f, -(h.thigh - h.knee) + h.plantar).y);
    }
    return best;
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
void lift(const Inputs &in, FootPlant &f, float ground_ankle, float step_s, float arc, bool phase_driven, Vec3 toward)
{
    const Vec3 at = flat_at(in, f, ground_ankle);
    Vec3 d = {toward.x - at.x, 0.0f, toward.z - at.z};
    const float len = horizontal(d);
    const Vec3 fwd = rotate(math::quat_yaw(model_yaw_of(in, f)), Vec3{0, 0, 1});
    f.strike = len > 1e-3f ? -dot(d, fwd) / len : 0.0f;  // forward: -1 (toes up)
    // The step starts at the flat lock with the foot's roll, which advance()
    // carries through the rocker (the target starts where the rolled ankle
    // is; from the flat lock without it, it jumped back by up to ~5 cm).
    f.mode = FootMode::kStep;
    f.step_from = to_world(in, at);
    f.step_from_yaw = f.lock_yaw;
    f.step_from_pitch = f.pitch;
    f.step_from_lift = 0.0f;
    f.pitch = 0.0f;
    f.step_u = 0.0f;
    f.step_s = step_s;
    f.step_arc = arc;
    f.phase_driven = phase_driven;
    f.swing_set = false;
}

// The human gait for a speed and a straight-legged hip height (m): the speed
// the gait carries (at most a sprint's), the forward stride (m), the duty
// factor, the walk -> run blend (0..1) and the lead's share.
struct Shape {
    float v_gait = 0, stride = 0, duty = kDutyWalk, run = 0, lead = kLeadWalk;
};
Shape shape_for(float speed, float hip_h)
{
    Shape sh;
    const float gl = kGravity * std::fmax(hip_h, 0.1f);
    sh.v_gait = std::fmin(speed, std::sqrt(kSprintFroude * gl));
    const float vh = sh.v_gait / std::sqrt(gl);  // sqrt(Fr)
    const float w0 = std::sqrt(kWalkFr), w1 = std::sqrt(kRunFr), w2 = std::sqrt(kSprintFroude);
    sh.run = clampf((vh - w0) / (w1 - w0), 0.0f, 1.0f);
    const float sprint = clampf((vh - w1) / (w2 - w1), 0.0f, 1.0f);
    sh.duty = kDutyWalk + (kDutyRun - kDutyWalk) * sh.run + (kDutySprint - kDutyRun) * sprint;
    sh.lead = kLeadWalk + (kLeadRun - kLeadWalk) * sh.run;
    sh.stride = kStrideCoef * hip_h * std::pow(vh * vh, kStrideExp);
    return sh;
}

// How far the hip can travel over a planted foot in exact contact (m, along
// the motion; the gait's diagnostic):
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

// A step's roll at progress u toward its target's flat place t (yaw: the
// foot's now): the lift-off's roll fading out, and over the swing's second
// half the roll it will stand at where it is heading (the heel strike, the
// gait's articulation at touchdown, rolled on toward the hip as far as the
// leg needs), so the touchdown is continuous with the stance's roll. Goes
// through the rocker (the target starts at the rolled ankle and lands on the
// rolled one). *pitch adds the late roll toward the side facing the motion
// (the landing contact), back to the contact roll at touchdown.
float swing_rocker(const Rig &rig, const FootPlant &f, const Stance &st, int side, Vec3 t, float yaw, float u, Vec3 hip,
                   float reach, float *pitch)
{
    bool reached = false;
    const float strike = f.phase_driven ? articulation(0.0f, along_foot(st.dir, yaw), st.articulate) : 0.0f;
    const float contact = least_roll(rig, side, t, yaw, strike, hip, reach, &reached);
    const float w = smoothstep(clampf((u - 0.5f) / 0.5f, 0.0f, 1.0f));
    const float rocker = f.step_from_pitch * (1.0f - smoothstep(u)) + contact * w;
    const float late = u > 0.4f ? std::sin(kPi * (u - 0.4f) / 0.6f) : 0.0f;
    *pitch = rocker + late * f.strike * kStrikeDeg * kPi / 180.0f;
    return rocker;
}

// A step's yaw (model) at its progress.
float step_yaw(const Inputs &in, const FootPlant &f, const Stance &st, int side)
{
    const float from = wrap(f.step_from_yaw - world_yaw(in));
    return wrap(from + wrap(st.yaw[side] - from) * smoothstep(std::fmin(1.0f, f.step_u)));
}

// Re-plans a step in flight from where its target is now (its place, height,
// yaw and roll kept), at progress 0: entering or leaving the cycle, a step
// changes where it lands, and at its progress the target jumped.
void replan(const Rig &rig, const Inputs &in, FootPlant &f, const Stance &st, int side, float ground_ankle, Vec3 hip,
            float reach)
{
    // From the last target as posed (the human swing's reshaping and the
    // rocker included): the flat place under it is the target less the
    // rocker's offset at its pitch (the same for any place), so at progress
    // 0 advance() lands on it again with the same roll.
    (void)hip, (void)reach;
    const float yaw = step_yaw(in, f, st, side);
    const float pitch = f.target_pitch;
    const Vec3 now = to_model(in, f.target_world);
    const Vec3 from = now - (rocker_pivot(rig, side, now, yaw, pitch) - now);
    f.step_from = to_world(in, on_ground(from, ground_ankle));
    f.step_from_lift = from.y - ground_ankle;
    f.step_from_yaw = wrap(yaw + world_yaw(in));
    f.step_from_pitch = pitch;
    f.step_u = 0.0f;
    f.swing_set = false;
}

void gait_enter(const Rig &rig, const Inputs &in, Plant &plant, const Stance &st, const Vec3 hip[2],
                const float reach[2], Vec3 dir, float duty, const float ground_ankle[2])
{
    // A foot in a stepper step (moving off again before a step ended)
    // becomes the cycle's swing, re-planned from where it is: the phase at
    // its lift-off, the landing the cycle's. (Kept at its progress, its
    // target jumped by the progress times the step from the stepper's spot
    // to the cycle's landing, up to ~20 cm.) Both feet down, the one farther
    // behind along the motion lifts first: its phase starts just short of
    // its lift-off.
    for (int s = 0; s < 2; s++) {
        FootPlant &f = plant.foot[s];
        if (f.mode != FootMode::kStep) continue;
        replan(rig, in, f, st, s, ground_ankle[s], hip[s], reach[s]);
        f.phase_driven = true;
        plant.phase = wrap01(duty - 0.5f * (float)s);
        plant.gait = true;
        return;
    }
    float behind[2];
    for (int s = 0; s < 2; s++) behind[s] = -dot(flat_at(in, plant.foot[s], ground_ankle[s]) - hip[s], dir);
    const int first = behind[1] > behind[0] ? 1 : 0;
    plant.phase = wrap01(duty - 1e-4f - 0.5f * (float)first);
    plant.gait = true;
}

void gait_exit(const Rig &rig, const Inputs &in, Plant &plant, const Stance &st, const Vec3 hip[2],
               const float reach[2], const float ground_ankle[2], float swing_s)
{
    // Swings in flight finish as stepper steps over the rest of their swing
    // time, re-planned from where they are to the stepper's spot; the
    // stepper takes over from there.
    for (int s = 0; s < 2; s++) {
        FootPlant &f = plant.foot[s];
        if (f.mode == FootMode::kStep && f.phase_driven) {
            const float left = (1.0f - clampf(f.step_u, 0.0f, 1.0f)) * swing_s;
            replan(rig, in, f, st, s, ground_ankle[s], hip[s], reach[s]);
            f.phase_driven = false;
            f.step_s = std::fmax(kStepMinS, left);
        }
    }
    plant.gait = false;
}

// One frame of the cycle: the phase, the lift-offs and touchdowns it passes,
// the swings' progress and landings, the stance feet's articulation and roll.
void gait_update(const Rig &rig, const Inputs &in, Plant &plant, Stance &st, const float ground_ankle[2],
                 const Vec3 hip[2], const float reach[2], const float leg_length[2], Vec3 v, float speed,
                 StepWhy began[2], Output *out)
{
    const float dt = std::fmax(0.0f, in.dt);
    const Vec3 dir = speed > 1e-4f ? v * (1.0f / speed) : Vec3{};
    const Shape sh = shape_for(speed, leg_length[0] + rig.ankle_h[0]);
    const float duty = sh.duty;
    // The legs' frame (st.yaw: the facing turned by the legs' turn at the hips):
    // the motion along and across the legs.
    const Quat facing = math::quat_yaw(st.yaw[0]);
    const float fore = dot(dir, rotate(facing, Vec3{0, 0, 1}));
    const float sideways = std::fabs(dot(dir, rotate(facing, Vec3{1, 0, 0})));
    const float backward = std::fmax(0.0f, -fore);
    const float off_facing = 1.0f + kCycleSideways * sideways * sideways + kCycleBackward * backward * backward;
    // Across, the hip's travel over a standing foot is at most the hip's
    // frontal range (the sidestep, kAbductDeg / kAdductDeg).
    const Vec3 hip_mid = (hip[0] + hip[1]) * 0.5f;
    const float hip_h = std::fmax(0.1f, hip_mid.y - ground_ankle[0]);
    const float abduct = hip_h * std::tan(kAbductDeg * kPi / 180.0f), adduct = hip_h * std::tan(kAdductDeg * kPi / 180.0f);
    const float stride_human =
        std::fmin(sh.stride / off_facing, (abduct + adduct) / (duty * std::fmax(sideways, 1e-3f)));
    const float hz = std::fmin(kCycleMaxHz, sh.v_gait / std::fmax(stride_human, 1e-3f));
    const float v_carry = std::fmin(sh.v_gait, hz * stride_human);  // the speed the gait carries
    plant.cycle_hz =
        plant.cycle_hz > 0.0f ? plant.cycle_hz + (hz - plant.cycle_hz) * (1.0f - std::exp(-dt / kCycleTau)) : hz;
    const float period = 1.0f / plant.cycle_hz;
    const float swing_s = (1.0f - duty) * period;
    // The stride at this cadence and the hip's travel over a standing foot;
    // the stance sits under the body by the lead's share. The gait's
    // kinematics come before exact contact: under a standing hip the legs
    // can't reach the touchdown and toe-off places of a human stride, so the
    // foot rolls (the heel strike, the toe-off) and the straight leg points
    // at what is left (advance(), the leg IK). Only speed past what the gait
    // carries (a sprint, the cadence cap) slips the ground under the feet
    // (the standing feet, the places swings leave from and land on), so the
    // slip has no switch either.
    const float stride = v_carry * period;
    const float travel = stride * duty;
    const float lead = sh.lead * travel;
    const float extent = kStanceSlack * std::fmax(lead, travel - lead);
    const float slip = speed - v_carry;
    const float arc = clampf(kArcBase + kArcPerMps * speed, kArcBase, kArcTop);
    const float width = kGaitWidthWalk + (kGaitWidthRun - kGaitWidthWalk) * sh.run;
    // The swing's human profile, sized by the stride it covers: the speed
    // whose forward stride (Alexander's) this direction's is (stride ∝
    // v^(2 kStrideExp)), its walk -> run and sprint blends and peak knee.
    {
        const float v_eq = sh.v_gait * std::pow(std::fmin(1.0f, stride_human / std::fmax(sh.stride, 1e-3f)),
                                                0.5f / kStrideExp);
        const Shape se = shape_for(v_eq, leg_length[0] + rig.ankle_h[0]);
        const float gl = kGravity * (leg_length[0] + rig.ankle_h[0]);
        const float vh = se.v_gait / std::sqrt(gl);
        FootPlant::SwingProfile &sp = st.swing;
        sp.run = se.run;
        sp.sprint = clampf((vh - 1.0f) / (std::sqrt(kSprintFroude) - 1.0f), 0.0f, 1.0f);
        sp.knee = (kSwingKneeWalk + (kSwingKneeRun - kSwingKneeWalk) * se.run +
                   (kSwingKneeSprint - kSwingKneeRun) * sp.sprint) * kPi / 180.0f;
        sp.fwd = std::fmax(0.0f, fore) * std::fmax(0.0f, fore);
        sp.back = backward * backward;
        sp.lat = sideways * sideways;
        const float n = sp.fwd + sp.back + sp.lat;
        if (n > 1e-4f) sp.fwd /= n, sp.back /= n, sp.lat /= n;
        else sp.fwd = 1.0f, sp.back = sp.lat = 0.0f;
        sp.weight = st.articulate;
        SwingPose peak;
        peak.knee = sp.knee;
        out->swing_knee_human_deg =
            on_posture(peak, rig.thigh_len[0], rig.shin_len[0], reach[0] / leg_length[0], hip_h).knee * 180.0f / kPi;
        out->swing_heel_human = human_heel_peak(rig, st, hip_h, reach[0]);
    }
    out->lateral_limit = abduct;

    const float old = plant.phase;
    plant.phase = wrap01(old + plant.cycle_hz * dt);
    // The landings: under the hip joints' midpoint when the swing ends (the
    // body moves on over the ground for the swing's remaining time), led by
    // the lead, on the stance line across: the rest stance's narrowed
    // (human step width) along the legs, the middle of the hip's frontal
    // range sideways (a sidestep's wide base, each foot on its own side),
    // blended by the motion's share across. Fore and aft the stance is the
    // hips', not the rest stance's (the reference foot, ~6 cm behind them).
    // Each stays on its own side of the other foot as that will stand at
    // this one's touchdown: where it stands, or where it lands if swinging
    // (both world-fixed), weighted by the share of kCrossWindow around the
    // touchdown it stands for. A foot in the air then doesn't count (against
    // a swing's place in the air, trailing across behind it when
    // sidestepping, the rule pushed the other foot ~35 cm out). The share is
    // constant while the phase runs and the same across the other's lift-off
    // and touchdown (the same stance interval), so the landing doesn't jump.
    Vec3 lands[2];
    float remain[2];
    {
        const Vec3 mid = (st.rest[0] + st.rest[1]) * 0.5f;
        const Vec3 across = rotate(facing, Vec3{1, 0, 0});
        const float lat_share = sideways * sideways;
        for (int s = 0; s < 2; s++) {
            const float b = wrap01(plant.phase + 0.5f * (float)s);
            const float remaining = (b >= duty ? 1.0f - b : 0.0f) * period;
            remain[s] = remaining;
            const float out_sign = s == 0 ? 1.0f : -1.0f;
            const float line_fwd = dot(st.rest[s] - mid, across) * width;
            const float line_side = dot(hip[s] - hip_mid, across) + out_sign * 0.5f * (abduct - adduct);
            // Fore and aft in the legs' frame from the leg's own hip (turned
            // at the hips under a forward pelvis, the hip joints stagger
            // along the legs: each leg reaches from its own).
            const Vec3 legs_fwd = rotate(facing, Vec3{0, 0, 1});
            const Vec3 under = Vec3{hip_mid.x, ground_ankle[s], hip_mid.z} + legs_fwd * dot(hip[s] - hip_mid, legs_fwd);
            lands[s] = under + across * (line_fwd + (line_side - line_fwd) * lat_share) +
                       dir * (v_carry * remaining + lead);
            lands[s].y = ground_ankle[s];
        }
    }
    for (int s = 0; s < 2; s++) {
        FootPlant &f = plant.foot[s];
        const float a = wrap01(old + 0.5f * (float)s), b = wrap01(plant.phase + 0.5f * (float)s);
        Vec3 land = lands[s];
        const FootPlant &o = plant.foot[1 - s];
        const bool other_swings = o.mode == FootMode::kStep && o.phase_driven;
        float stand_from = -1e9f, stand_to = 1e9f;  // the other's stance, s from now
        if (other_swings) {
            stand_from = remain[1 - s];
            stand_to = stand_from + duty * period;
        } else if (o.mode == FootMode::kPlanted) {
            const float bo = wrap01(plant.phase + 0.5f * (float)(1 - s));
            stand_to = bo < duty ? (duty - bo) * period : 0.0f;
        }
        const float r0 = remain[s] - 0.5f * kCrossWindow, r1 = remain[s] + 0.5f * kCrossWindow;
        const float share = clampf((std::fmin(stand_to, r1) - std::fmax(stand_from, r0)) / kCrossWindow, 0.0f, 1.0f);
        Vec3 kept = land;
        if (share > 0.0f &&
            keep_own_side(kept, s, other_swings ? lands[1 - s] : other_place(in, o, ground_ankle[1 - s]), st.yaw[s])) {
            land = land + (kept - land) * share;
            out->crossing_fixed[s] = true;
        }
        if (f.mode == FootMode::kStep && f.phase_driven && passed(a, b, 0.0f)) {
            plant_at(in, f, land, st.yaw[s], ground_ankle[s]);  // touchdown
            f.articulated = true;
            out->touchdown[s] = true;
        }
        // Lift-off: a standing foot inside its swing window (not only one
        // passing its start: speeding up shrinks the duty factor, which can
        // move the start behind a standing foot's phase).
        if (f.mode == FootMode::kPlanted && b >= duty) {
            lift(in, f, ground_ankle[s], swing_s, arc * leg_length[s], true, land);
            began[s] = StepWhy::kGait;
        }
        if (f.mode == FootMode::kStep && f.phase_driven) {
            if (!f.swing_set) {  // the swing's profile, from its first frame
                f.swing = st.swing;
                f.swing_set = true;
            }
            if (slip > 0.0f) f.step_from = to_world(in, to_model(in, f.step_from) + dir * (slip * dt));
            // Never backward (slowing down grows the duty factor, which can
            // move the swing's start ahead of its phase).
            f.step_u = std::fmax(f.step_u, clampf((b - duty) / (1.0f - duty), 0.0f, 1.0f));
            st.spot[s] = land;
        } else if (f.mode == FootMode::kPlanted) {
            // Stance: the foot slips by the speed past what the gait carries,
            // articulates (the heel strike, the heel rise; from a gait
            // touchdown on: a foot the stepper planted has no phase to follow
            // until its next landing, and starting it mid-stance snapped its
            // roll) and rolls on toward the hip as far as the leg needs. Out
            // of reach it stays (the leg points at it) unless farther ahead
            // or behind the hip along the motion than the plan's extent (a
            // change of speed or direction mid-stance): then it slides back
            // to that extent.
            if (slip > 0.0f) f.lock = to_world(in, flat_at(in, f, ground_ankle[s]) + dir * (slip * dt));
            const float start = f.articulated ? articulation(clampf(b / duty, 0.0f, 1.0f),
                                                             along_foot(dir, model_yaw_of(in, f)), st.articulate)
                                              : 0.0f;
            if (!roll(rig, in, f, s, ground_ankle[s], hip[s], reach[s], start)) {
                const Vec3 at = flat_at(in, f, ground_ankle[s]);
                const float along = dot(at - hip[s], dir);
                if (std::fabs(along) > extent) {
                    f.lock = to_world(in, at - dir * (along - std::copysign(extent, along)));
                    roll(rig, in, f, s, ground_ankle[s], hip[s], reach[s], start);
                }
            }
        }
        // (A stepper step still under way when the cycle began ends at the
        // stepper's spot, through advance().)
    }
    float front = 0.0f;
    out->gait = true;
    out->cycle_hz = plant.cycle_hz;
    out->duty = duty;
    out->stance_carry = stance_travel(rig, hip[0], reach[0], ground_ankle[0], dir, st.yaw[0], 0, &front);
    out->stance_demand = travel;
    out->slip = slip;
    out->stride = stride;
    out->stride_human = stride_human;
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

float legs_turn(const Inputs &in, Plant &plant, float facing, float *travel)
{
    const float dt = std::fmax(0.0f, in.dt);
    const Vec3 v = rotate(conj(in.world_q), plant.velocity);
    const float speed = plant.started ? horizontal(v) : 0.0f;
    const float alpha = speed > 1e-3f ? wrap(std::atan2(v.x, v.z) - facing) : 0.0f;
    // Folded into the forward half (a back-diagonal turns into a backpedal),
    // at most the hips' rotation reach for the angle.
    const float fold = std::fabs(alpha) <= 0.5f * kPi ? alpha : alpha - std::copysign(kPi, alpha);
    const float most = kHipRotDeg * kPi / 180.0f * std::fabs(std::sin(2.0f * alpha));
    const float fade = smoothstep(clampf((speed - kTurnV0) / (kTurnV1 - kTurnV0), 0.0f, 1.0f));
    const float target = std::copysign(std::fmin(std::fabs(fold), most), fold) * fade;
    if (!plant.started) {
        plant.legs_turn = 0.0f;
    } else {
        plant.legs_turn += (target - plant.legs_turn) * (1.0f - std::exp(-dt / kTurnTau));
    }
    plant.travel = alpha;
    *travel = alpha;
    return plant.legs_turn;
}

void begin(const Rig &rig, const Inputs &in, Plant &plant, Vec3 root, float pelvis_yaw, float legs_yaw,
           const float ground_ankle[2], Stance &st)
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

    // The motion's direction and the gait articulation's fade-in by speed.
    const float speed = horizontal(v);
    st.dir = speed > 1e-4f ? Vec3{v.x / speed, 0.0f, v.z / speed} : Vec3{};
    st.articulate = smoothstep(clampf((speed - kArticulateV0) / (kArticulateV1 - kArticulateV0), 0.0f, 1.0f));

    const Quat pelvis = math::quat_yaw(pelvis_yaw), legs = math::quat_yaw(legs_yaw);
    for (int s = 0; s < 2; s++) {
        // The rest stance: the ankle under the hip joint across (people stand
        // with their ankles about under their hips; the reference pose is a
        // bind pose, its legs spread), at the reference foot's place fore and
        // aft of it; the hip joint turned with the pelvis, the foot's offset
        // from it with the leg (its rotation about the hip joint).
        const Vec3 root_ref = rig.ref_model_t[rig.bone.root];
        const Vec3 thigh_ref = rig.ref_model_t[rig.bone.thigh[s]];
        const Vec3 hip = {thigh_ref.x - root_ref.x, 0.0f, thigh_ref.z - root_ref.z};
        const Vec3 foot = {0.0f, 0.0f, rig.ref_model_t[rig.bone.foot[s]].z - thigh_ref.z};
        st.rest[s] = on_ground(root + rotate(pelvis, hip) + rotate(legs, foot), ground_ankle[s]);
        st.yaw[s] = legs_yaw;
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
    t.y += f.step_from_lift * (1.0f - e);  // a step re-planned in the air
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
        gait_enter(rig, in, plant, st, hip, reach, dir, shape_for(speed, leg_length[0] + rig.ankle_h[0]).duty,
                   ground_ankle);
    } else if (plant.gait && speed < kGaitExit) {
        const float period = plant.cycle_hz > 0.0f ? 1.0f / plant.cycle_hz : kStepS;
        gait_exit(rig, in, plant, st, hip, reach, ground_ankle,
                  (1.0f - shape_for(speed, leg_length[0] + rig.ankle_h[0]).duty) * period);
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
        lift(in, f, ground_ankle[s], st.step_s, arc, false, st.spot[s]);
    }
}

Vec3 advance(const Rig &rig, const Inputs &in, FootPlant &f, const Stance &st, int side, float ground_ankle, Vec3 hip,
             float reach, float *yaw, float *pitch)
{
    const float dt = std::fmax(0.0f, in.dt);
    if (f.mode == FootMode::kStep && !f.phase_driven) {
        f.step_u += f.step_s > 0.0f ? dt / f.step_s : 1.0f;
        if (f.step_u >= 1.0f) plant_at(in, f, st.spot[side], st.yaw[side], ground_ankle);  // where the step ends
    }
    Vec3 t = desired(in, f, st, side, ground_ankle);
    if (f.mode == FootMode::kStep) {
        const float u = std::fmin(1.0f, f.step_u);
        *yaw = step_yaw(in, f, st, side);
        const float rocker = swing_rocker(rig, f, st, side, t, *yaw, u, hip, reach, pitch);
        t = rocker_pivot(rig, side, t, *yaw, rocker);
        t.y += f.step_arc * std::sin(kPi * u);
        f.heel_h = heel_point(rig, side, t, *yaw, *pitch).y - (ground_ankle - rig.ankle_h[side]);
        if (f.phase_driven) t = human_swing(rig, st, f, side, t, hip, reach, u, ground_ankle, *yaw, pitch, &f.heel_h);
    } else {
        f.heel_h = 0.0f;
        *yaw = model_yaw_of(in, f);
        *pitch = f.pitch;
        t = rocker_pivot(rig, side, t, *yaw, f.pitch);
    }
    f.target = t;
    f.target_world = to_world(in, t);
    f.target_pitch = *pitch;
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
