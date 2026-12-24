// Room-scale placement — see room_scale.hpp.

#include "vr/room_scale.hpp"

#include <cmath>
#include <cstring>

#include "game/character.hpp"
#include "log.hpp"
#include "vr/camera_table.hpp"
#include "vr/full_body.hpp"
#include "vr/view_fade.hpp"

namespace mc2vr::room_scale {

namespace {

using math::Quat;
using math::Vec3;

// The body centre behind the eyes, along the head's horizontal forward
// (LOCAL, player metres): nodding and turning the head don't move the body.
constexpr float kNeckBack = 0.10f;
// Fastest room-scale request (world m/s); the rest stays requested.
constexpr float kMaxSpeed = 6.0f;
// Requests below this (world m) don't run the phase; they accumulate.
constexpr float kMinMove = 0.001f;
// A phantom jump between frames past this (world m) is a teleport; a head
// jump in LOCAL past this (player m) is a recentre. Either resets the anchor.
constexpr float kTeleport = 1.0f;
constexpr float kRecentre = 0.5f;
// The gap (world m) the wall fade starts and is black at.
constexpr float kFadeStart = 0.05f, kFadeFull = 0.30f;
// A gap past this (world m) counts as blocked in the report.
constexpr float kBlocked = 0.02f;

struct Window {
    uint64_t frames = 0;      // on_pre_step with the player's actor
    uint64_t unstepped = 0;   // ... not stepped this frame (throttled) or without an owner
    uint64_t full_rate = 0;   // ... with the full-rate flag set
    uint64_t time_off = 0;    // stepped with the owner's time != dt
    float time_ratio_max = 0; // max owner time / dt
    int cap_min = 256, cap_max = -1;
    int player_passes_max = 0;
    uint64_t player_passes_sum = 0;
    int loop_max = 0;
    uint64_t loop_capped = 0;  // frames whose loop stopped at its cap with the player's time left
    uint64_t moved = 0;        // stepped frames measured
    double speed_sum = 0;      // horizontal phantom motion / dt, m/s
    float speed_max = 0;
    double vel_sum = 0;        // horizontal proxy velocity after the post-step, m/s
    double speed_vel_err_sum = 0;  // |motion speed - velocity speed|
    float dy_max = 0;          // |vertical phantom motion| per frame, m
    float last_pos[3] = {};
    // Room-scale.
    uint64_t tracking = 0;     // frames with the tracked body live
    uint64_t held = 0;         // ... the engine not allowing the phase
    uint32_t resets = 0, teleports = 0, recentres = 0, releases = 0;
    uint64_t phases = 0;       // phases run
    uint64_t turns = 0;        // base turns the anchor pivoted about the head
    double wanted_sum = 0;     // requested (clamped) per phase, m
    double moved_sum = 0;      // achieved per phase, m
    uint64_t clamped = 0;      // requests over kMaxSpeed
    uint64_t blocked = 0;      // frames ending with a gap past kBlocked
    double gap_sum = 0;
    float gap_max = 0;
    float fade_max = 0;
    float last_anchor[2] = {};
};
Window w;

// Per frame, update thread.
uint8_t *g_actor = nullptr;
bool g_stepped = false;
float g_dt = 0;
float g_p0[3] = {};
int g_player_passes = 0;

// Room-scale state, update thread.
bool g_tracking = false;     // the anchor is live
Vec3 g_wanted{};             // this frame's full request (world), before the clamp
Vec3 g_moved{};              // this frame's achieved motion (world)
bool g_have_last_p = false;  // g_last_p: the phantom after last frame's step
float g_last_p[3] = {};
bool g_have_last_hp = false;
Vec3 g_last_hp{};
Vec3 g_last_fwd{0, 0, -1};   // the head's last usable horizontal forward (LOCAL)

uint8_t *owner_of(uint8_t *actor)
{
    uint8_t *proxy = *reinterpret_cast<uint8_t **>(actor + game::human_actor::kProxy);
    return proxy != nullptr ? *reinterpret_cast<uint8_t **>(proxy + game::human_proxy::kOwner) : nullptr;
}

const float *phantom_translation(uint8_t *actor)
{
    const uint8_t *phantom = *reinterpret_cast<uint8_t **>(actor + game::human_actor::kPhantom);
    return phantom != nullptr ? reinterpret_cast<const float *>(phantom + game::human_phantom::kTranslation)
                              : nullptr;
}

template <typename T>
T field(const uint8_t *base, uintptr_t off)
{
    T v;
    std::memcpy(&v, base + off, sizeof v);
    return v;
}

Vec3 horizontal(Vec3 v) { return {v.x, 0, v.z}; }

// The body target in LOCAL: the HMD minus the neck offset along the head's
// horizontal forward (held while the head looks straight up or down).
Vec3 neck_point(Quat hq, Vec3 hp)
{
    Vec3 f = horizontal(math::rotate(hq, Vec3{0, 0, -1}));
    const float n = math::length(f);
    if (n > 0.3f) {
        f = f * (1.0f / n);
        g_last_fwd = f;
    } else {
        f = g_last_fwd;
    }
    return hp - f * kNeckBack;
}

void release()
{
    if (!g_tracking) return;
    g_tracking = false;
    camera_table::set_anchor({0, 0, 0});
    w.releases++;
}

void observe_step(uint8_t *player, float dt)
{
    g_actor = player;
    g_stepped = false;
    g_player_passes = 0;
    if (player == nullptr) return;
    w.frames++;
    if (player[game::human_actor::kFullRate] != 0) w.full_rate++;
    uint8_t *owner = owner_of(player);
    const float *p = phantom_translation(player);
    if (player[game::human_actor::kStepped] == 0 || owner == nullptr || p == nullptr) {
        w.unstepped++;
        return;
    }
    g_stepped = true;
    g_dt = dt;
    std::memcpy(g_p0, p, sizeof g_p0);
    const float t = field<float>(owner, game::human_owner::kRemaining);
    if (std::fabs(t - dt) > 1e-5f) w.time_off++;
    if (dt > 0 && t / dt > w.time_ratio_max) w.time_ratio_max = t / dt;
    const int cap = owner[game::human_owner::kPassCap];
    if (cap < w.cap_min) w.cap_min = cap;
    if (cap > w.cap_max) w.cap_max = cap;
}

}  // namespace

Request on_pre_step(uint8_t *player, float dt, bool can_move)
{
    observe_step(player, dt);
    g_wanted = {0, 0, 0};
    g_moved = {0, 0, 0};

    const float *rows = full_body::base_rows();
    Quat hq;
    Vec3 hp;
    if (player == nullptr || rows == nullptr || !camera_table::frame_union(&hq, &hp)) {
        release();
        g_have_last_hp = false;
        return {};
    }
    w.tracking++;

    // Resets: becoming live, a teleport (the phantom jumped since last
    // frame's step), a recentre (the head jumped in LOCAL).
    bool reset = !g_tracking;
    if (g_stepped && g_have_last_p) {
        const float dx = g_p0[0] - g_last_p[0], dy = g_p0[1] - g_last_p[1], dz = g_p0[2] - g_last_p[2];
        if (dx * dx + dy * dy + dz * dz > kTeleport * kTeleport) {
            reset = true;
            w.teleports++;
        }
    }
    if (g_have_last_hp && math::distance(hp, g_last_hp) > kRecentre) {
        reset = true;
        w.recentres++;
    }
    g_last_hp = hp;
    g_have_last_hp = true;

    const Vec3 neck = neck_point(hq, hp);
    if (reset) {
        camera_table::set_anchor(horizontal(neck));
        g_tracking = true;
        w.resets++;
    }

    // The request: the body target's world offset from the character origin.
    const Vec3 d = horizontal(camera_table::union_offset(rows, camera_table::anchored(neck)));
    g_wanted = d;
    if (!can_move) {
        w.held++;
        return {};
    }
    Vec3 dm = d;
    const float len = math::length(d), cap = kMaxSpeed * dt;
    if (len > cap) {
        dm = d * (cap / len);
        w.clamped++;
    }
    if (math::length(dm) < kMinMove) return {};
    w.phases++;
    w.wanted_sum += math::length(dm);
    return {true, dm};
}

void on_room_moved(Vec3 moved)
{
    const float *rows = full_body::base_rows();
    if (!g_tracking || rows == nullptr) return;
    moved = horizontal(moved);
    g_moved = moved;
    w.moved_sum += math::length(moved);
    // The body moved under the head: the anchor follows it, so the head stays
    // where it was in the world.
    const Vec3 a = camera_table::anchor() + horizontal(camera_table::union_offset_inverse(rows, moved));
    camera_table::set_anchor(a);
    w.last_anchor[0] = a.x;
    w.last_anchor[1] = a.z;
}

void on_base_turned(const float *old_rows, const float *new_rows)
{
    if (!g_tracking || std::memcmp(old_rows, new_rows, 12 * sizeof(float)) == 0) return;
    Quat hq;
    Vec3 hp;
    if (!camera_table::frame_union(&hq, &hp)) return;
    // Keep the head's horizontal world offset from the base: the same world
    // vector along the new base, carried back into LOCAL.
    const Vec3 head = horizontal(hp);
    const Vec3 world = horizontal(camera_table::union_offset(old_rows, head - camera_table::anchor()));
    const Vec3 a = head - horizontal(camera_table::union_offset_inverse(new_rows, world));
    camera_table::set_anchor(a);
    w.turns++;
}

void on_passes(uint8_t *player, int passes)
{
    if (passes > w.loop_max) w.loop_max = passes;
    if (player == nullptr || player != g_actor || !g_stepped) return;
    const uint8_t *owner = owner_of(player);
    if (owner == nullptr) return;
    g_player_passes = owner[game::human_owner::kPassCount];
    w.player_passes_sum += (uint64_t)g_player_passes;
    if (g_player_passes > w.player_passes_max) w.player_passes_max = g_player_passes;
    if (field<float>(owner, game::human_owner::kRemaining) > 1.1920929e-07f &&
        g_player_passes < owner[game::human_owner::kPassCap]) {
        w.loop_capped++;
    }
}

void on_post_step(uint8_t *player)
{
    // The wall fade: what the body couldn't follow.
    float alpha = 0.0f;
    if (g_tracking) {
        const float gap = math::length(g_wanted - g_moved);
        w.gap_sum += gap;
        if (gap > w.gap_max) w.gap_max = gap;
        if (gap > kBlocked) w.blocked++;
        alpha = (gap - kFadeStart) / (kFadeFull - kFadeStart);
        alpha = alpha < 0.0f ? 0.0f : alpha > 1.0f ? 1.0f : alpha;
        if (alpha > w.fade_max) w.fade_max = alpha;
    }
    view_fade::set(view_fade::kRoomScale, alpha);

    g_have_last_p = false;
    if (player == nullptr || player != g_actor || !g_stepped || !(g_dt > 0)) return;
    const float *p = phantom_translation(player);
    const uint8_t *proxy = *reinterpret_cast<uint8_t **>(player + game::human_actor::kProxy);
    if (p == nullptr || proxy == nullptr) return;
    std::memcpy(g_last_p, p, sizeof g_last_p);
    g_have_last_p = true;
    const float dx = p[0] - g_p0[0], dy = p[1] - g_p0[1], dz = p[2] - g_p0[2];
    const float speed = std::sqrt(dx * dx + dz * dz) / g_dt;
    const float *v = reinterpret_cast<const float *>(proxy + game::human_proxy::kVelocity);
    const float vel = std::sqrt(v[0] * v[0] + v[2] * v[2]);
    w.moved++;
    w.speed_sum += speed;
    if (speed > w.speed_max) w.speed_max = speed;
    w.vel_sum += vel;
    w.speed_vel_err_sum += std::fabs(speed - vel);
    if (std::fabs(dy) > w.dy_max) w.dy_max = std::fabs(dy);
    std::memcpy(w.last_pos, p, sizeof w.last_pos);
}

void report_window()
{
    const Window win = w;
    w = Window{};
    if (win.frames == 0) return;
    const auto avg = [](double sum, uint64_t n) { return n != 0 ? (float)(sum / (double)n) : 0.0f; };
    MC2VR_LOG("room: step | player frames=%llu unstepped=%llu full-rate=%llu | owner time != dt %llu (max %.2f x) "
              "pass cap %d..%d | player passes avg %.2f max %d, loop max %d (capped with time left %llu)",
              (unsigned long long)win.frames, (unsigned long long)win.unstepped, (unsigned long long)win.full_rate,
              (unsigned long long)win.time_off, (double)win.time_ratio_max, win.cap_min, win.cap_max,
              (double)avg((double)win.player_passes_sum, win.moved), win.player_passes_max, win.loop_max,
              (unsigned long long)win.loop_capped);
    MC2VR_LOG("room: motion | phantom horizontal avg %.2f max %.2f m/s, proxy velocity avg %.2f m/s, |diff| avg "
              "%.3f m/s, vertical max %.3f m/frame | last (%.2f, %.2f, %.2f)",
              (double)avg(win.speed_sum, win.moved), (double)win.speed_max, (double)avg(win.vel_sum, win.moved),
              (double)avg(win.speed_vel_err_sum, win.moved), (double)win.dy_max, (double)win.last_pos[0],
              (double)win.last_pos[1], (double)win.last_pos[2]);
    MC2VR_LOG("room: follow | tracking=%llu held=%llu | resets %u (teleports %u recentres %u) releases %u | "
              "phases=%llu wanted %.1f achieved %.1f mm/phase (clamped %llu) turns %llu | gap avg %.1f max %.1f mm, blocked "
              "%llu frames, fade max %.2f | anchor x %.2f z %.2f",
              (unsigned long long)win.tracking, (unsigned long long)win.held, win.resets, win.teleports,
              win.recentres, win.releases, (unsigned long long)win.phases,
              (double)avg(win.wanted_sum, win.phases) * 1000.0, (double)avg(win.moved_sum, win.phases) * 1000.0,
              (unsigned long long)win.clamped, (unsigned long long)win.turns, (double)avg(win.gap_sum, win.tracking) * 1000.0,
              (double)win.gap_max * 1000.0, (unsigned long long)win.blocked, (double)win.fade_max,
              (double)win.last_anchor[0], (double)win.last_anchor[1]);
}

}  // namespace mc2vr::room_scale
