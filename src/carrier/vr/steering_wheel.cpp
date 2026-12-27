// The steering wheel the VR driver's hands hold — see steering_wheel.hpp.

#include "vr/steering_wheel.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "hooks/frame_tick.hpp"
#include "log.hpp"
#include "qpc.hpp"
#include "vr/interaction_game.hpp"
#include "vr/seat_view.hpp"

namespace mc2vr::steering_wheel {

namespace {

using math::Vec3;
using namespace interaction;

constexpr float kPi = 3.14159265f;
constexpr uint16_t kKindWheel = 1;
// The rim a hand can take (offered) and the wheel a hand holds: separate ids,
// so the rim stays offered to the free hand while the other holds it (the
// core doesn't offer an item that is held).
constexpr uint32_t kRimId = 1;
constexpr uint32_t kHeldId = 2;
// A palm within this of the rim (m) can take hold.
constexpr float kReach = 0.10f;
// With no hand on it the wheel returns to centre with this time constant (s).
constexpr float kReturnTau = 0.15f;

float g_lock = 90.0f * kPi / 180.0f;  // conf wheel_lock_deg

struct State {
    bool valid = false;  // the seat has a wheel
    Geometry geo;
    float angle = 0.0f;        // radians, + = left
    float angle_ref = 0.0f;    // the angle at the last rebase
    bool held[kHands] = {};
    float hand_ref[kHands] = {};  // each holding hand's angle on the rim at the last rebase
    float pedal[kHands] = {};     // this frame's trigger of each holding hand
    uint64_t pedal_frame = 0;
    int64_t last_t = 0;
    uint32_t steer_vehicle = 0;  // the vehicle the held wheel's steer was posted for
    uint64_t steer_frame = 0;
} g;

struct Window {
    uint64_t held_frames = 0;
    float angle_min = 0.0f, angle_max = 0.0f;
    uint32_t grabs = 0, releases = 0;
    uint64_t posted = 0, direct_steps = 0;
} w;

float wrap(float a)
{
    while (a > kPi) a -= 2.0f * kPi;
    while (a < -kPi) a += 2.0f * kPi;
    return a;
}

// A seat-space point's angle about the column (counter-clockwise as the
// driver sees it) and its distance from the rim; false when it's on the axis.
bool rim_coords(Vec3 p, float *phi, float *rim_dist, Vec3 *rim_point)
{
    const Vec3 d = p - g.geo.centre;
    const float x = math::dot(d, g.geo.right), y = math::dot(d, g.geo.up), z = math::dot(d, g.geo.normal);
    const float radial = std::sqrt(x * x + y * y);
    if (radial < 1e-4f) return false;
    *phi = std::atan2(y, x);
    const float dr = radial - g.geo.radius;
    *rim_dist = std::sqrt(dr * dr + z * z);
    if (rim_point != nullptr) {
        *rim_point = g.geo.centre + (g.geo.right * x + g.geo.up * y) * (g.geo.radius / radial);
    }
    return true;
}

Vec3 rim_at(float phi)
{
    return g.geo.centre + (g.geo.right * std::cos(phi) + g.geo.up * std::sin(phi)) * g.geo.radius;
}

// A hand's tracked grip in seat space (the controller, not the pinned palm).
bool hand_seat(const Frame &f, int h, Vec3 *out)
{
    if (!f.grip_ok(h)) return false;
    return seat_view::stage_to_seat(f.hand[h].grip.pos, out);
}

// The holding hands' reference: the angle now, each hand's place on the rim now.
void rebase(const Frame &f)
{
    g.angle_ref = g.angle;
    for (int h = 0; h < kHands; h++) {
        if (!g.held[h]) continue;
        Vec3 p;
        float phi, dist;
        if (hand_seat(f, h, &p) && rim_coords(p, &phi, &dist, nullptr)) g.hand_ref[h] = phi;
    }
}

void release_all()
{
    for (int h = 0; h < kHands; h++) g.held[h] = false;
}

class WheelProvider final : public Provider {
public:
    WheelProvider() : Provider("wheel") {}

    bool serves(uint32_t situation) const override { return situation == kSituationVehicle; }

    void update(const Frame &f, Publisher &pub) override
    {
        const int64_t t = qpc::now();
        float dt = g.last_t != 0 ? (float)((double)(t - g.last_t) / (double)qpc::freq()) : 0.0f;
        if (dt > 0.1f) dt = 0.1f;
        g.last_t = t;

        const bool on = g.valid && f.active && seat_view::running();
        if (!on) {
            release_all();
            g.angle *= std::exp(-dt / kReturnTau);
            return;
        }
        // The angle from the holding hands.
        int n = 0;
        float turn = 0.0f;
        for (int h = 0; h < kHands; h++) {
            Vec3 p;
            float phi, dist;
            if (!g.held[h] || !hand_seat(f, h, &p) || !rim_coords(p, &phi, &dist, nullptr)) continue;
            turn += wrap(phi - g.hand_ref[h]);
            n++;
        }
        if (n > 0) {
            const float a = g.angle_ref + turn / (float)n;
            g.angle = a > g_lock ? g_lock : a < -g_lock ? -g_lock : a;
            w.held_frames++;
            if (g.angle < w.angle_min) w.angle_min = g.angle;
            if (g.angle > w.angle_max) w.angle_max = g.angle;
        } else if (!g.held[0] && !g.held[1]) {
            g.angle *= std::exp(-dt / kReturnTau);
        }

        // The rim: one grab region, each hand's nearest rim point.
        Interactable item;
        item.kind = kKindWheel;
        item.id = kRimId;
        item.indicator = true;
        // As the gun's support grip: the ring shows only while a hand's grab
        // would take hold, at that hand's grab point on the rim (it slides
        // around the rim with the hand).
        item.indicator_when_active = true;
        item.reach = kReach;
        // The representative point (the core's range test): the rim point
        // nearest the nearer free hand, else the centre.
        Vec3 rep = g.geo.centre;
        float rep_dist = -1.0f;
        for (int h = 0; h < kHands; h++) {
            Vec3 p, rim;
            float phi, dist;
            if (g.held[h] || !hand_seat(f, h, &p) || !rim_coords(p, &phi, &dist, &rim)) continue;
            if (rep_dist < 0.0f || dist < rep_dist) {
                rep = rim;
                rep_dist = dist;
            }
        }
        Vec3 rep_world;
        item.has_point = seat_view::seat_to_world(rep, &rep_world);
        item.point = rep_world;
        for (int h = 0; h < kHands; h++) {
            Vec3 p, rim;
            float phi, dist;
            if (g.held[h] || !hand_seat(f, h, &p) || !rim_coords(p, &phi, &dist, &rim)) continue;
            Interactable::Test &test = item.hand[h];
            test.dist = dist;
            test.ok = dist <= kReach;
            Vec3 rim_world;
            if (seat_view::seat_to_world(rim, &rim_world)) {
                test.has_point = true;
                test.point = rim_world;
            }
        }
        if (item.has_point) pub.add(item);
        for (int h = 0; h < kHands; h++) {
            if (g.held[h]) pub.hold(h, kKindWheel, kHeldId);
        }
    }

    void activate(const Frame &f, int hand, const Interactable &item) override
    {
        if (item.kind != kKindWheel || item.id != kRimId || !g.valid) return;
        g.held[hand] = true;
        rebase(f);
        w.grabs++;
        MC2VR_LOG("wheel: %s hand took hold at %.0f deg on the rim (wheel %.0f deg)", hand == 0 ? "left" : "right",
                  g.hand_ref[hand] * 180.0f / kPi, g.angle * 180.0f / kPi);
    }

    void release(const Frame &f, int hand, const Hold &) override
    {
        g.held[hand] = false;
        rebase(f);
        w.releases++;
    }

    bool hold_update(const Frame &f, int hand, const Hold &, const HandInput &in) override
    {
        if (g.pedal_frame != f.number) {
            g.pedal[0] = g.pedal[1] = 0.0f;
            g.pedal_frame = f.number;
        }
        g.pedal[hand] = in.fire_value;
        return false;
    }

    const char *describe(Text what, uint16_t, uint32_t, char *, size_t) const override
    {
        return what == Text::kKind ? "steering wheel" : nullptr;
    }
};

WheelProvider g_provider;

} // namespace

bool set_lock(const char *value)
{
    char *end = nullptr;
    const double v = strtod(value, &end);
    if (end == value || *end != 0 || !(v >= 20.0 && v <= 540.0)) return false;
    g_lock = (float)(v * kPi / 180.0);
    return true;
}

void on_seat_taken() { g = State{}; }

void on_seat_left()
{
    if (g.valid) MC2VR_LOG("wheel: seat left");
    g = State{};
}

void set_geometry(const Geometry *geo)
{
    if (geo == nullptr) {
        if (g.valid) release_all();  // the provider's next pass returns the angle to centre
        g.valid = false;
        return;
    }
    g.valid = true;
    g.geo = *geo;
}

float angle() { return g.angle; }

Drive drive()
{
    Drive d;
    d.held = g.valid && (g.held[0] || g.held[1]);
    if (!d.held) return d;
    d.steer = g.angle / g_lock;
    const bool fresh = hooks::frame_count() - g.pedal_frame <= 1;
    d.throttle = fresh && g.held[1] ? g.pedal[1] : 0.0f;
    d.brake = fresh && g.held[0] ? g.pedal[0] : 0.0f;
    return d;
}

void on_steer_posted(uint32_t vehicle)
{
    g.steer_vehicle = vehicle;
    g.steer_frame = hooks::frame_count();
    w.posted++;
}

bool direct_for(uint32_t vehicle)
{
    if (vehicle == 0 || vehicle != g.steer_vehicle || hooks::frame_count() - g.steer_frame > 1) return false;
    w.direct_steps++;
    return true;
}

bool hand_pin(int side, Vec3 *palm)
{
    if (!g.valid || side < 0 || side >= kHands || !g.held[side]) return false;
    *palm = rim_at(g.hand_ref[side] + (g.angle - g.angle_ref));
    return true;
}

Provider &interaction_provider() { return g_provider; }

void report_window()
{
    const Window win = w;
    w = Window{};
    if (!g.valid && win.grabs == 0 && win.releases == 0 && win.held_frames == 0) return;
    MC2VR_LOG("wheel: window held frames %llu | steer posted %llu, direct physics steps %llu | angle %.0f..%.0f deg "
              "(lock %.0f) | grabs %u releases %u | now %.0f deg, hands %c%c",
              (unsigned long long)win.held_frames, (unsigned long long)win.posted,
              (unsigned long long)win.direct_steps, win.angle_min * 180.0f / kPi, win.angle_max * 180.0f / kPi,
              g_lock * 180.0f / kPi, win.grabs, win.releases, g.angle * 180.0f / kPi,
              g.held[0] ? 'L' : '-', g.held[1] ? 'R' : '-');
}

} // namespace mc2vr::steering_wheel
