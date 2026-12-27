// The first-person seat view and its transitions — see seat_view.hpp.

#include "vr/seat_view.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "game/animation.hpp"
#include "game/player.hpp"
#include "game/vehicle.hpp"
#include "game/weapons.hpp"
#include "hooks/frame_tick.hpp"
#include "log.hpp"
#include "qpc.hpp"
#include "vr/body_retarget.hpp"
#include "vr/camera_table.hpp"
#include "vr/full_body.hpp"
#include "vr/player_calibration.hpp"
#include "vr/poser_link.hpp"
#include "vr/render_size.hpp"
#include "vr/steering_wheel.hpp"
#include "vr/tracking.hpp"
#include "vr/view_fade.hpp"

namespace mc2vr::seat_view {

namespace {

using math::Quat;
using math::Vec3;

constexpr float kFadeOutS = 0.2f;
constexpr float kFadeInS = 0.25f;
// Black is held this many polls on each side of a cut: the VP uploaded in a
// frame is built from the previous frame's table fill (docs/camera.md).
constexpr int kBlackHold = 3;
// A transition that waits this long in black ends anyway (logged).
constexpr float kBlackTimeoutS = 5.0f;
// The eye sample must be this recent at the cut (frames).
constexpr uint64_t kEyeMaxAge = 10;
// A seat with a generated hips hardpoint (HP_VR_SeatHips_<seat hardpoint>, the
// seat animation's pelvis baked offline) is taken at once. Otherwise the seat
// is taken from the settled seated pose: the get-in action finishes
// (the seat moment) while the body is still on its way in (live 2026-12-23:
// the head 22 cm toward the door at 0.2 s, settled by 2 s). Settled = the
// pelvis moved less than kEyeStillM per frame for kEyeStillFrames frames; the
// cut waits for it in black, at most kSettleMaxS. The pelvis is the effective
// one (full_body: from Bone_Hips; the Root bone itself never moves, so a
// check on it passed at once and the get-in's tail showed in the seated body).
constexpr float kEyeStillM = 0.0015f;
constexpr int kEyeStillFrames = 12;
constexpr float kSettleMaxS = 1.5f;
// No animated eye at the cut: a seated eye in the seat frame (logged).
constexpr Vec3 kFallbackEye = {0.0f, 0.8f, 0.05f};
constexpr int kChestJoint = 9;  // SMPL spine3 (docs/egoposer.md "Outputs")

enum class Phase { OnFoot, Entering, ToSeat, Seated, Exiting };

// Where the seat eye's pelvis came from.
enum class PelvisSource { None, Hips, Animation, Fallback };
const char *phase_name(Phase p)
{
    switch (p) {
    case Phase::OnFoot: return "on foot";
    case Phase::Entering: return "entering";
    case Phase::ToSeat: return "to seat";
    case Phase::Seated: return "seated";
    case Phase::Exiting: return "exiting";
    }
    return "?";
}

template <typename T> T field(const void *base, uintptr_t off)
{
    T v;
    std::memcpy(&v, static_cast<const uint8_t *>(base) + off, sizeof(T));
    return v;
}

struct Situation {
    uintptr_t base_vtbl = 0;  // the base mode's vtable (0 = none)
    const void *base = nullptr;
    uint32_t human = 0;
    uint32_t seat = 0;        // Rider_GetSeat
};

Situation read_situation()
{
    Situation s;
    const uint8_t *player = game::Player_GetByIndex(0);
    if (player == nullptr) return s;
    s.human = field<uint32_t>(player, game::player::kHuman);
    const uint8_t *mode = field<const uint8_t *>(player, game::player::kModes);
    for (int guard = 0; mode != nullptr && guard < 32; guard++) {
        const uintptr_t vt = field<uintptr_t>(mode, 0);
        if (vt == game::player_mode::kOnFootVtbl || vt == game::player_mode::kVehicleEnterVtbl ||
            vt == game::player_mode::kVehicleVtbl) {
            s.base_vtbl = vt;
            s.base = mode;
            break;
        }
        mode = field<const uint8_t *>(mode, game::player_mode::kNext);
    }
    if (s.human != 0) s.seat = game::Rider_GetSeat(s.human);
    return s;
}

// The seated baseline (STAGE, player metres).
struct Baseline {
    bool valid = false;
    float head_y = 0.0f;  // the head's real STAGE height at the cut (the log)
    Vec3 standing;   // the head's standing point: recorded x/z, height = the standing eye height
    Vec3 forward;    // the recorded torso heading (horizontal unit)
    bool from_torso = false;
};

struct State {
    uint64_t frame = ~0ull;
    int64_t last_t = 0;
    Phase phase = Phase::OnFoot;
    const void *seat_mode = nullptr;  // the PlayerModeVehicle the seat was taken under
    uint32_t human = 0, seat = 0;
    bool invisible = false;           // the seat's bIsRiderInvisible: the stock camera stays
    bool driver = false;              // the seat's bIsDriverSeat
    // The last composed seat frame (seat_camera): axes (s0 left, s1 up, s2 forward), origin.
    Vec3 frame_s[3], frame_o;
    uint64_t frame_frame = 0;
    uint32_t frame_vehicle = 0, frame_rider = 0;  // the seat_camera call that composed it
    float alpha = 0.0f, target = 0.0f;
    int black_polls = 0;              // consecutive polls at full black
    float black_s = 0.0f;             // seconds at full black in this transition
    int hold_after_cut = 0;           // polls of black kept after the cut
    bool frozen = false;
    // The last base the fill showed (entry rows, position at [12..14]).
    float base[16] = {};
    bool have_base = false;
    float prev_base_y = 0.0f;         // the base height one fill earlier (the freeze log)
    // The seat taken at the cut.
    Vec3 eye_model = kFallbackEye;
    PelvisSource pelvis_source = PelvisSource::None;
    bool pelvis_resolved = false;     // the source checked against the vehicle's hardpoints (logged once per seat)
    Vec3 pelvis;                      // the seat eye's pelvis (seat space)
    uint32_t hips_hash = 0;           // its hardpoint when from one
    uint32_t cur_human = 0;           // this poll's player human
    uint32_t cam_vehicle = 0;         // the vehicle of the last CamCar update for the player's human
    uint64_t cam_vehicle_frame = 0;
    Baseline baseline;
    // The rider's pose, last sample (model space).
    Vec3 anim_pelvis, anim_eye, upright;  // upright: the reference pelvis -> eyes
    RiderPose anim_pose;
    uint32_t anim_eye_character = 0;
    uint64_t anim_eye_frame = 0;
    int anim_eye_still = 0;           // consecutive samples with the pelvis within kEyeStillM of the previous
} g;

struct Window {
    uint64_t seat_frames = 0, no_frame = 0, rider_root_frames = 0, frozen_fills = 0, script_fills = 0;
    uint32_t cuts = 0, timeouts = 0, fallback_eyes = 0, no_baseline = 0;
} w;

void set_phase(Phase p, const Situation &s, const char *why)
{
    if (p == g.phase) return;
    if (p != Phase::Seated && p != Phase::OnFoot) g.hold_after_cut = 0;  // a new transition: black stays
    MC2VR_LOG("seat: %s -> %s (%s; seat %08X, frame %llu)", phase_name(g.phase), phase_name(p), why, s.seat,
              (unsigned long long)hooks::frame_count());
    g.phase = p;
    g.black_polls = 0;
    g.black_s = 0.0f;
}

bool record_baseline(Baseline *out)
{
    *out = Baseline{};
    if (!render_size::hmd_in_use()) return false;
    Quat hq;
    Vec3 hp;
    tracking::Pose t2l;
    if (!camera_table::frame_union(&hq, &hp) || !tracking::tracking_in_local(&t2l)) return false;
    const Quat q_ls = math::normalized(t2l.rot);  // STAGE -> LOCAL
    const Vec3 head = rotate(conj(q_ls), hp - t2l.pos);
    const float eye_h = player_calibration::eye_height();
    out->standing = {head.x, eye_h > 0.0f ? eye_h : head.y, head.z};
    out->head_y = head.y;
    // The torso: EgoPoser's chest joint (canonical +z forward), else the HMD's heading (-z).
    Vec3 f = rotate(conj(q_ls) * hq, Vec3{0, 0, -1});
    static poser_link::Body body;  // update thread
    if (poser_link::latest(body)) {
        const float *r = body.joint[kChestJoint].global_rot;
        const Vec3 chest = rotate(math::normalized({r[0], r[1], r[2], r[3]}), Vec3{0, 0, 1});
        if (chest.x * chest.x + chest.z * chest.z > 0.25f) {
            f = chest;
            out->from_torso = true;
        }
    }
    f.y = 0.0f;
    const float n = math::length(f);
    if (!(n > 1e-3f)) return false;
    out->forward = f * (1.0f / n);
    out->valid = true;
    return true;
}

// The axis a hardpoint row points along, unit (its matrix may carry scale).
Vec3 unit_row(const float *row)
{
    Vec3 out = math::load3(row);
    math::normalize(out, &out);
    return out;
}

// The seat's generated hips hardpoint (seat_fit: "HP_VR_SeatHips_" + the seat
// hardpoint's hash, 8 upper-case hex digits; the asset tool's name hash, the
// engine's Lti_LazyNameHash) on vehicle, the rider linked to that seat: its
// origin in seat space (the rider link's hardpoint after the link's local
// pose, as seat_camera composes the seat frame), i.e. the seat animation's
// settled pelvis. Its axes are the seat's (unused). False: no link, or the
// model has no such hardpoint.
bool hips_pelvis(uint32_t vehicle, uint32_t rider, Vec3 *pelvis, uint32_t *hips_hash)
{
    if (vehicle == 0 || rider == 0) return false;
    const auto *link = static_cast<const game::PhysicalLinkRecord *>(game::Relation_FindRecord(
        reinterpret_cast<const void *>(game::g_Rel_RuntimePhysicalLink), rider, vehicle));
    if (link == nullptr) return false;
    char name[32];
    std::snprintf(name, sizeof name, "HP_VR_SeatHips_%08X", link->parent_hash);
    const uint32_t hash = game::bone_name_hash(name);
    alignas(16) float hp[16], sp[16];
    if (game::Object_GetHardpointWorldMatrix(vehicle, hash, hp) < 1 ||
        game::Object_GetHardpointWorldMatrix(vehicle, link->parent_hash, sp) < 1)
        return false;
    const Vec3 s0 = unit_row(&sp[0]), s1 = unit_row(&sp[4]), s2 = unit_row(&sp[8]);
    const auto to_world = [&](Vec3 v) { return s0 * v.x + s1 * v.y + s2 * v.z; };
    const Quat lq = math::normalized({link->local.quat[0], link->local.quat[1], link->local.quat[2], link->local.quat[3]});
    const Vec3 so = math::load3(&sp[12]) + to_world(math::load3(link->local.pos));
    const Vec3 l0 = to_world(rotate(lq, Vec3{1, 0, 0})), l1 = to_world(rotate(lq, Vec3{0, 1, 0})),
               l2 = to_world(rotate(lq, Vec3{0, 0, 1}));
    const Vec3 d = math::load3(&hp[12]) - so;
    *pelvis = {math::dot(d, l0), math::dot(d, l1), math::dot(d, l2)};
    *hips_hash = hash;
    return true;
}

// The seat eye's pelvis, one source per seat: the seat's generated hips
// hardpoint when the vehicle (0 = not known yet) has one, else derived from
// the animation (the settled pose's effective pelvis, the last sample), else
// the fallback eye. Eye = pelvis + the reference pose's upright torso.
// Logged once per seat, when the vehicle is known.
void choose_pelvis(uint32_t vehicle, uint32_t rider)
{
    const uint64_t now = hooks::frame_count();
    const bool sample = g.anim_eye_character == rider && now - g.anim_eye_frame <= kEyeMaxAge;
    Vec3 hips;
    uint32_t hash = 0;
    // the upright offset is the reference pose's: any sample of this rider has it
    if (g.anim_eye_character == rider && hips_pelvis(vehicle, rider, &hips, &hash)) {
        g.pelvis_source = PelvisSource::Hips;
        g.pelvis = hips;
        g.hips_hash = hash;
        g.eye_model = hips + g.upright;
    } else if (sample) {
        g.pelvis_source = PelvisSource::Animation;
        g.pelvis = g.anim_pelvis;
        g.eye_model = g.anim_pelvis + g.upright;  // the seated hips, an upright torso
    } else {
        if (g.pelvis_source != PelvisSource::Fallback) {
            w.fallback_eyes++;
            MC2VR_LOG("seat: ERROR no animated eye sample for %08X at the seat moment (last %08X frame %llu) — "
                      "fallback eye (%.2f, %.2f, %.2f)",
                      rider, g.anim_eye_character, (unsigned long long)g.anim_eye_frame, kFallbackEye.x,
                      kFallbackEye.y, kFallbackEye.z);
        }
        g.pelvis_source = PelvisSource::Fallback;
        g.pelvis = g.anim_pelvis;
        g.eye_model = kFallbackEye;
    }
    if (vehicle == 0) return;
    g.pelvis_resolved = true;
    if (g.pelvis_source == PelvisSource::Hips) {
        const Vec3 d = (g.anim_pelvis - hips) * 100.0f;
        MC2VR_LOG("seat: seat %08X pelvis: hips from HP_VR_SeatHips (%08X) (%.3f, %.3f, %.3f) seat space | animated pelvis "
                  "now %s(%.3f, %.3f, %.3f), - the hips (%.1f, %.1f, %.1f) cm",
                  g.seat, hash, hips.x, hips.y, hips.z, sample ? "" : "(stale) ", g.anim_pelvis.x, g.anim_pelvis.y,
                  g.anim_pelvis.z, d.x, d.y, d.z);
    } else {
        MC2VR_LOG("seat: seat %08X pelvis: %s (%.3f, %.3f, %.3f) seat space (no HP_VR_SeatHips on vehicle %08X)", g.seat,
                  g.pelvis_source == PelvisSource::Animation ? "derived from the animation" : "fallback eye",
                  g.pelvis.x, g.pelvis.y, g.pelvis.z, vehicle);
    }
}

// The vehicle of this frame's (or the last frame's) CamCar update for the player's human, 0 = none.
uint32_t cam_vehicle(uint32_t human)
{
    return human != 0 && g.cur_human == human && hooks::frame_count() - g.cam_vehicle_frame <= 2 ? g.cam_vehicle : 0;
}

void take_seat(const Situation &s)
{
    g.seat_mode = s.base;
    g.human = s.human;
    g.seat = s.seat;
    const game::SeatParameters *sp = s.seat != 0 ? game::SeatParameters_Find(s.seat) : nullptr;
    g.invisible = sp != nullptr && (sp->flags & game::kSeatRiderInvisible) != 0;
    g.driver = sp != nullptr && (sp->flags & game::kSeatDriver) != 0;
    // The source: resolved now when the vehicle is known, else provisional
    // (from the animation) until the first seat_camera, still in black.
    g.pelvis_resolved = false;
    g.pelvis_source = PelvisSource::None;
    choose_pelvis(cam_vehicle(s.human), s.human);
    if (!record_baseline(&g.baseline)) w.no_baseline++;
    w.cuts++;
    // The steering wheel's hands and angle start afresh (vr/steering_wheel.hpp).
    steering_wheel::on_seat_taken();
    MC2VR_LOG("seat: taken seat %08X flags %08X (%s) eye model (%.3f, %.3f, %.3f) = pelvis (%.3f, %.3f, %.3f) [%s] + upright "
              "(%.3f, %.3f, %.3f) [animated eyes (%.3f, %.3f, %.3f)] after %.2f s in black (%s) | baseline %s standing "
              "(%.2f, %.2f, %.2f) head now y %.2f (%+.2f m from standing) forward (%.2f, %.2f) from %s",
              s.seat, sp != nullptr ? sp->flags : 0u, g.invisible ? "rider invisible: stock camera" : "first person",
              g.eye_model.x, g.eye_model.y, g.eye_model.z, g.pelvis.x, g.pelvis.y, g.pelvis.z,
              !g.pelvis_resolved                              ? "pending the vehicle"
              : g.pelvis_source == PelvisSource::Hips      ? "HP_VR_SeatHips"
              : g.pelvis_source == PelvisSource::Animation ? "animation"
                                                           : "fallback",
              g.upright.x, g.upright.y, g.upright.z, g.anim_eye.x, g.anim_eye.y, g.anim_eye.z, g.black_s,
              g.pelvis_source == PelvisSource::Hips ? "hips: no wait"
              : g.anim_eye_still >= kEyeStillFrames ? "settled"
                                                    : "NOT settled", g.baseline.valid ? "valid" : "none",
              g.baseline.standing.x, g.baseline.standing.y, g.baseline.standing.z, g.baseline.head_y,
              g.baseline.head_y - g.baseline.standing.y, g.baseline.forward.x,
              g.baseline.forward.z, g.baseline.from_torso ? "torso" : "head");
}

void step_fade(float dt)
{
    if (g.target > g.alpha) {
        g.alpha = std::fmin(g.target, g.alpha + dt / kFadeOutS);
    } else if (g.target < g.alpha) {
        g.alpha = std::fmax(g.target, g.alpha - dt / kFadeInS);
    }
    if (g.alpha >= 1.0f) {
        g.black_polls++;
        g.black_s += dt;
    } else {
        g.black_polls = 0;
    }
    view_fade::set(view_fade::kSeatView, g.alpha);
}

// Black long enough for the cut.
bool black_ready() { return g.black_polls >= kBlackHold; }

bool timed_out(const Situation &s, const char *what)
{
    if (g.black_s < kBlackTimeoutS) return false;
    w.timeouts++;
    MC2VR_LOG("seat: ERROR %s still pending after %.1f s in black (base %08X, seat %08X) — ending the transition",
              what, g.black_s, (unsigned)s.base_vtbl, s.seat);
    return true;
}

// Whether the seat being taken has a generated hips hardpoint (the vehicle
// known from this frame's CamCar update).
bool seat_has_hips(const Situation &s)
{
    Vec3 p;
    uint32_t h;
    return hips_pelvis(cam_vehicle(s.human), s.human, &p, &h);
}

void advance(const Situation &s)
{
    using namespace game::player_mode;
    const bool on_foot = s.base_vtbl == kOnFootVtbl;
    // Entering starts with the enter request (the rider's row exists, the body
    // stops posing), which can be a frame before the base mode turns
    // VehicleEnter; that frame's on-foot camera has no posed body (its
    // fallback eye), so the freeze must already hold the frame before.
    const bool requested = on_foot && s.seat != 0 && (g.phase == Phase::OnFoot || g.phase == Phase::Entering);
    const bool entering = s.base_vtbl == kVehicleEnterVtbl || requested;
    const bool in_seat_mode = s.base_vtbl == kVehicleVtbl;

    if (g.hold_after_cut > 0 && (g.phase == Phase::Seated || g.phase == Phase::OnFoot)) {
        // Black kept after a cut, then fade in.
        if (--g.hold_after_cut == 0) g.target = 0.0f;
    }

    switch (g.phase) {
    case Phase::OnFoot:
        if (entering) {
            g.frozen = g.have_base;
            MC2VR_LOG("seat: freeze at base y %.3f (the fill before: %.3f)", g.base[13], g.prev_base_y);
            set_phase(Phase::Entering, s, requested ? "enter requested" : "enter accepted");
        } else if (in_seat_mode) {
            g.frozen = g.have_base;
            g.target = 1.0f;
            set_phase(Phase::ToSeat, s, "seated without entering");
        }
        break;
    case Phase::Entering:
        if (in_seat_mode) {
            g.target = 1.0f;
            set_phase(Phase::ToSeat, s, "seat moment");
        } else if (!entering) {
            g.target = 1.0f;
            set_phase(Phase::Exiting, s, "enter ended without a seat");
        }
        break;
    case Phase::ToSeat:
        if (on_foot || s.base_vtbl == 0) {
            set_phase(Phase::Exiting, s, "left before the cut");
            break;
        }
        // Black, and the seat's hips hardpoint known (no wait), or the
        // seated pose settled (or waited long enough for it).
        if ((black_ready() && (seat_has_hips(s) || g.anim_eye_still >= kEyeStillFrames || g.black_s >= kSettleMaxS)) ||
            timed_out(s, "the seat cut")) {
            take_seat(s);
            g.frozen = false;
            g.hold_after_cut = kBlackHold;
            set_phase(Phase::Seated, s, "cut");
        }
        break;
    case Phase::Seated:
        if (in_seat_mode && s.base != g.seat_mode) {
            g.frozen = g.have_base;
            g.target = 1.0f;
            steering_wheel::on_seat_left();
            set_phase(Phase::ToSeat, s, "seat change");
        } else if (!in_seat_mode) {
            g.frozen = g.have_base;
            g.target = 1.0f;
            steering_wheel::on_seat_left();
            set_phase(Phase::Exiting, s, entering ? "re-entering" : "exit start");
        }
        break;
    case Phase::Exiting:
        if (entering) {
            set_phase(Phase::Entering, s, "enter accepted");
            break;
        }
        if (in_seat_mode) {
            set_phase(Phase::ToSeat, s, "seated again");
            break;
        }
        if ((black_ready() && s.seat == 0 && on_foot) || timed_out(s, "the exit")) {
            g.frozen = false;
            g.hold_after_cut = kBlackHold;
            g.seat_mode = nullptr;
            g.seat = 0;
            steering_wheel::on_seat_left();
            set_phase(Phase::OnFoot, s, "cut");
        }
        break;
    }
}

// Rows of a rotation (row vectors) from a quaternion: the model axes in world.
void quat_rows(Quat q, Vec3 *r0, Vec3 *r1, Vec3 *r2)
{
    *r0 = rotate(q, Vec3{1, 0, 0});
    *r1 = rotate(q, Vec3{0, 1, 0});
    *r2 = rotate(q, Vec3{0, 0, 1});
}

// Every 2 s while the seat view runs: the composed seat frame against the
// rider's root (last frame's attach), and the seat eye against the rider's
// current animated eyes, both in the seat's axes (x left, y up, z forward), cm.
void check_frame(uint32_t rider, Vec3 origin, Vec3 s0, Vec3 s1, Vec3 s2, Vec3 eye_world)
{
    static uint64_t last = 0;
    const uint64_t now = hooks::frame_count();
    if (now - last < 180) return;
    last = now;
    game::Pose rp;
    if (!game::PoseStore_GetPoseByHandle(rider, &rp)) return;
    const Quat rq = math::normalized({rp.quat[0], rp.quat[1], rp.quat[2], rp.quat[3]});
    const Vec3 rpos = math::load3(rp.pos);
    const auto local = [&](Vec3 v) { return Vec3{math::dot(v, s0), math::dot(v, s1), math::dot(v, s2)} * 100.0f; };
    const Vec3 d_origin = local(rpos - origin);
    const float fwd_dot = math::dot(rotate(rq, Vec3{0, 0, 1}), s2);
    const float up_dot = math::dot(rotate(rq, Vec3{0, 1, 0}), s1);
    Vec3 d_eye{};
    const bool fresh = g.anim_eye_character == rider && now - g.anim_eye_frame <= 2;
    if (fresh) d_eye = local(rpos + rotate(rq, g.anim_eye) - eye_world);
    const Vec3 d_pelvis = (g.anim_pelvis + g.upright - g.eye_model) * 100.0f;
    MC2VR_LOG("seat: frame check | rider root - seat frame (%.1f, %.1f, %.1f) cm, forward dot %.4f up dot %.4f | "
              "pelvis now %s(%.3f, %.3f, %.3f), its eye - the seat eye (%.1f, %.1f, %.1f) cm | animated eyes - seat "
              "eye (%.1f, %.1f, %.1f) cm",
              d_origin.x, d_origin.y, d_origin.z, fwd_dot, up_dot, fresh ? "" : "(stale) ", g.anim_pelvis.x,
              g.anim_pelvis.y, g.anim_pelvis.z, d_pelvis.x, d_pelvis.y, d_pelvis.z, d_eye.x, d_eye.y, d_eye.z);
}

// The seat view's base rotation for a seat with axes s0 (its left), s1 (up),
// s2 (forward): LOCAL's recorded torso heading onto the seat's forward, LOCAL
// up onto the seat's up (rows = the camera's axes, as the fill reads them:
// right = -row0). True with *p0_local = the standing point in LOCAL when the
// baseline applies; false: LOCAL's forward onto the seat's, no offset.
bool base_rows(Vec3 s0, Vec3 s1, Vec3 s2, float *mtx, Vec3 *p0_local)
{
    Vec3 t = {0, 0, -1};
    *p0_local = {0, 0, 0};
    tracking::Pose t2l;
    const bool baseline = g.baseline.valid && tracking::tracking_in_local(&t2l);
    if (baseline) {
        const Quat q_ls = math::normalized(t2l.rot);
        t = rotate(q_ls, g.baseline.forward);
        t.y = 0.0f;
        const float n = math::length(t);
        t = n > 1e-3f ? t * (1.0f / n) : Vec3{0, 0, -1};
        *p0_local = rotate(q_ls, g.baseline.standing) + t2l.pos;
    }
    const Vec3 up = {0, 1, 0};
    const Vec3 right_t = math::cross(t, up);
    const Vec3 seat_right = s0 * -1.0f, seat_up = s1, seat_fwd = s2;
    const auto M = [&](Vec3 v) {
        return seat_right * math::dot(v, right_t) + seat_up * math::dot(v, up) + seat_fwd * math::dot(v, t);
    };
    math::store3(&mtx[0], M(Vec3{1, 0, 0}) * -1.0f);
    math::store3(&mtx[4], M(Vec3{0, 1, 0}));
    math::store3(&mtx[8], M(Vec3{0, 0, -1}));
    mtx[3] = mtx[7] = mtx[11] = 0.0f;
    return baseline;
}

} // namespace

void poll()
{
    const uint64_t frame = hooks::frame_count();
    if (frame == g.frame) return;
    g.frame = frame;
    const int64_t t = qpc::now();
    float dt = g.last_t != 0 ? (float)((double)(t - g.last_t) / (double)qpc::freq()) : 0.0f;
    g.last_t = t;
    if (dt > 0.1f) dt = 0.1f;  // a hitch doesn't skip a fade

    const Situation s = read_situation();
    g.cur_human = s.human;
    advance(s);
    step_fade(dt);
}

void on_entry_base(float *rows, uintptr_t camera_vtbl)
{
    poll();
    static constexpr int kIdx[12] = {0, 1, 2, 4, 5, 6, 8, 9, 10, 12, 13, 14};
    if (g.frozen && g.have_base && camera_vtbl != game::kCamScriptVtbl) {
        for (int i : kIdx) rows[i] = g.base[i];
        w.frozen_fills++;
        return;
    }
    if (g.frozen) w.script_fills++;
    g.prev_base_y = g.base[13];
    for (int i : kIdx) g.base[i] = rows[i];
    g.have_base = true;
}

bool active_for(const game::CamCar *camera)
{
    poll();
    if (camera->character != 0 && camera->character == g.cur_human) {
        g.cam_vehicle = camera->cam.target_handle;
        g.cam_vehicle_frame = hooks::frame_count();
    }
    return g.phase == Phase::Seated && !g.invisible && !full_body::preview() && camera->character == g.human &&
           g.human != 0;
}

bool pose_seated(uint32_t character)
{
    poll();
    return g.phase == Phase::Seated && !g.invisible && !full_body::preview() && character == g.human &&
           g.human != 0 && g.baseline.valid && render_size::hmd_in_use();
}

bool seated_frame(Vec3 hp_local, Vec3 *eye_model, Quat *stage_to_model)
{
    if (!g.baseline.valid) return false;
    // The seat view's mapping with the seat's axes as the model's (the rider's
    // root is the seat frame): the eye the camera renders, in model space.
    float rows[16];
    Vec3 p0_local;
    if (!base_rows(Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}, rows, &p0_local)) return false;
    *eye_model = g.eye_model + camera_table::union_offset(rows, hp_local - p0_local);
    // The facing: the recorded torso heading onto the seat's forward (model +Z).
    *stage_to_model = body_retarget::yaw_onto_z(g.baseline.forward);
    return true;
}

bool seat_camera(uint32_t vehicle, uint32_t rider, float *mtx)
{
    // The seat frame: the hardpoint the rider is linked to on the vehicle.
    const auto *link = static_cast<const game::PhysicalLinkRecord *>(game::Relation_FindRecord(
        reinterpret_cast<const void *>(game::g_Rel_RuntimePhysicalLink), rider, vehicle));
    float hp[16];
    Vec3 s0, s1, s2, origin;
    if (link != nullptr && game::Object_GetHardpointWorldMatrix(vehicle, link->parent_hash, hp) >= 1) {
        s0 = unit_row(&hp[0]);
        s1 = unit_row(&hp[4]);
        s2 = unit_row(&hp[8]);
        origin = math::load3(&hp[12]);
        // The link's local pose (identity for a seated rider) on top.
        const auto to_world = [&](Vec3 v) { return s0 * v.x + s1 * v.y + s2 * v.z; };
        const Quat lq =
            math::normalized({link->local.quat[0], link->local.quat[1], link->local.quat[2], link->local.quat[3]});
        Vec3 l0, l1, l2;
        quat_rows(lq, &l0, &l1, &l2);
        origin = origin + to_world(math::load3(link->local.pos));
        const Vec3 n0 = to_world(l0), n1 = to_world(l1), n2 = to_world(l2);
        s0 = n0;
        s1 = n1;
        s2 = n2;
    } else {
        // No link to this vehicle's hardpoint: the rider's own root, which the
        // attach pass put on the seat frame last frame (one frame behind).
        game::Pose rp;
        if (!game::PoseStore_GetPoseByHandle(rider, &rp)) {
            w.no_frame++;
            return false;
        }
        quat_rows(math::normalized({rp.quat[0], rp.quat[1], rp.quat[2], rp.quat[3]}), &s0, &s1, &s2);
        origin = math::load3(rp.pos);
        w.rider_root_frames++;
    }
    // The pelvis source, once per seat, now that the vehicle is known (the
    // cut's first frames are still black).
    if (!g.pelvis_resolved) choose_pelvis(vehicle, rider);
    const Vec3 eye_world = origin + s0 * g.eye_model.x + s1 * g.eye_model.y + s2 * g.eye_model.z;
    check_frame(rider, origin, s0, s1, s2, eye_world);
    g.frame_s[0] = s0;
    g.frame_s[1] = s1;
    g.frame_s[2] = s2;
    g.frame_o = origin;
    g.frame_frame = hooks::frame_count();
    g.frame_vehicle = vehicle;
    g.frame_rider = rider;

    // base + the fill's HMD offset = the seat eye when the head is at the standing point.
    Vec3 p0_local;
    const bool baseline = base_rows(s0, s1, s2, mtx, &p0_local);
    const Vec3 pos = baseline ? eye_world - camera_table::union_offset(mtx, p0_local) : eye_world;
    math::store3(&mtx[12], pos);
    mtx[15] = 1.0f;
    w.seat_frames++;
    return true;
}

bool running()
{
    poll();
    return g.phase == Phase::Seated && !g.invisible && hooks::frame_count() - g.frame_frame <= 2;
}

bool driver_seat() { return g.driver; }

bool seat_objects(uint32_t *vehicle, uint32_t *rider)
{
    if (!running() || g.frame_vehicle == 0 || g.frame_rider == 0) return false;
    *vehicle = g.frame_vehicle;
    *rider = g.frame_rider;
    return true;
}

bool stage_to_seat(Vec3 stage, Vec3 *seat)
{
    tracking::Pose t2l;
    if (!g.baseline.valid || !tracking::tracking_in_local(&t2l)) return false;
    float rows[16];
    Vec3 p0_local;
    if (!base_rows(Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}, rows, &p0_local)) return false;
    const Vec3 p_local = rotate(math::normalized(t2l.rot), stage) + t2l.pos;
    *seat = g.eye_model + camera_table::union_offset(rows, p_local - p0_local);
    return true;
}

bool seat_to_world(Vec3 seat, Vec3 *world)
{
    if (g.frame_frame == 0 || hooks::frame_count() - g.frame_frame > 2) return false;
    *world = g.frame_o + g.frame_s[0] * seat.x + g.frame_s[1] * seat.y + g.frame_s[2] * seat.z;
    return true;
}

void on_rider_pose(uint32_t character, const RiderPose &pose)
{
    const bool same = character == g.anim_eye_character && hooks::frame_count() - g.anim_eye_frame <= 2;
    g.anim_eye_still = same && math::distance(pose.pelvis, g.anim_pelvis) < kEyeStillM ? g.anim_eye_still + 1 : 0;
    g.anim_pelvis = pose.pelvis;
    g.anim_eye = pose.eyes;
    g.upright = pose.upright;
    g.anim_pose = pose;
    g.anim_eye_character = character;
    g.anim_eye_frame = hooks::frame_count();
}

void report_window()
{
    const Window win = w;
    w = Window{};
    if (win.seat_frames == 0 && win.cuts == 0 && win.frozen_fills == 0 && g.phase == Phase::OnFoot) return;
    MC2VR_LOG("seat: window phase %s | seat view frames %llu (from the rider's root %llu, no seat frame %llu) | frozen fills %llu (script "
              "camera kept %llu) | cuts %u timeouts %u fallback eyes %u no baseline %u | fade %.2f",
              phase_name(g.phase), (unsigned long long)win.seat_frames, (unsigned long long)win.rider_root_frames,
              (unsigned long long)win.no_frame,
              (unsigned long long)win.frozen_fills, (unsigned long long)win.script_fills, win.cuts, win.timeouts,
              win.fallback_eyes, win.no_baseline, g.alpha);
}

} // namespace mc2vr::seat_view
