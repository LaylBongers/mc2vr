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

// Per frame, update thread: the player's actor, whether it was stepped, and
// its phantom before the step (the teleport test).
uint8_t *g_actor = nullptr;
bool g_stepped = false;
float g_p0[3] = {};

// Room-scale state, update thread.
bool g_tracking = false;     // the anchor is live
Vec3 g_wanted{};             // this frame's full request (world), before the clamp
Vec3 g_moved{};              // this frame's achieved motion (world)
bool g_have_last_p = false;  // g_last_p: the phantom after last frame's step
float g_last_p[3] = {};
bool g_have_last_hp = false;
Vec3 g_last_hp{};
Vec3 g_last_fwd{0, 0, -1};   // the head's last usable horizontal forward (LOCAL)

const float *phantom_translation(uint8_t *actor)
{
    const uint8_t *phantom = *reinterpret_cast<uint8_t **>(actor + game::human_actor::kPhantom);
    return phantom != nullptr ? reinterpret_cast<const float *>(phantom + game::human_phantom::kTranslation)
                              : nullptr;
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
    const Vec3 a = camera_table::anchor();
    camera_table::set_anchor({0, 0, 0});
    w.releases++;
    MC2VR_LOG("room: released (no tracked first-person body) | anchor (%.3f, %.3f) -> LOCAL origin", (double)a.x,
              (double)a.z);
}

void note_step(uint8_t *player)
{
    g_actor = player;
    g_stepped = false;
    if (player == nullptr || player[game::human_actor::kStepped] == 0) return;
    const float *p = phantom_translation(player);
    if (p == nullptr) return;
    g_stepped = true;
    std::memcpy(g_p0, p, sizeof g_p0);
}

}  // namespace

Request on_pre_step(uint8_t *player, float dt, bool can_move)
{
    note_step(player);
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
    const char *why = reset ? "became live" : nullptr;
    if (g_stepped && g_have_last_p) {
        const float dx = g_p0[0] - g_last_p[0], dy = g_p0[1] - g_last_p[1], dz = g_p0[2] - g_last_p[2];
        if (dx * dx + dy * dy + dz * dz > kTeleport * kTeleport) {
            reset = true;
            why = "teleport";
            w.teleports++;
        }
    }
    if (g_have_last_hp && math::distance(hp, g_last_hp) > kRecentre) {
        reset = true;
        why = "recentre";
        w.recentres++;
    }
    g_last_hp = hp;
    g_have_last_hp = true;

    const Vec3 neck = neck_point(hq, hp);
    if (reset) {
        const Vec3 old_a = camera_table::anchor();
        MC2VR_LOG("room: anchor reset (%s) | (%.3f, %.3f) -> (%.3f, %.3f) LOCAL m, under the head (%.3f, %.3f, %.3f)", why,
                  (double)old_a.x, (double)old_a.z, (double)neck.x, (double)neck.z, (double)hp.x, (double)hp.y,
                  (double)hp.z);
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
    if (player == nullptr || player != g_actor || !g_stepped) return;
    const float *p = phantom_translation(player);
    if (p == nullptr) return;
    std::memcpy(g_last_p, p, sizeof g_last_p);
    g_have_last_p = true;
}

void report_window()
{
    const Window win = w;
    w = Window{};
    if (win.tracking == 0 && win.releases == 0) return;
    const auto avg = [](double sum, uint64_t n) { return n != 0 ? (float)(sum / (double)n) : 0.0f; };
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
