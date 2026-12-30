// Generic multi-surface 3D UI pointer & engine mouse bridge — see ui_pointer.hpp.

#include "vr/ui_pointer.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>

#include "game/menu.hpp"
#include "log.hpp"
#include "vr/hud.hpp"
#include "vr/tracking.hpp"

namespace mc2vr::ui_pointer {

namespace {

using math::Vec3;

constexpr float kFirePress = 0.65f;
constexpr float kFireRelease = 0.35f;
constexpr ULONGLONG kClickLockMs = 90;
constexpr float kClickLockUv = 0.012f;      // ~23 px on 1920
constexpr float kBeamMissLen = 2.0f;        // metres when pointing off all surfaces
constexpr float kBeamOriginOffset = 0.025f; // slight forward offset from aim origin

// Per-frame surface list (update thread).
Surface g_surfaces[kMaxSurfaces];
int g_surface_count = 0;

// Update-thread per-hand pointer state.
std::atomic<bool> g_active_flag{false};
bool g_was_active = false;
int g_primary_hand = 1;  // default right
bool g_trigger_down[2] = {};
bool g_trigger_armed[2] = {};
bool g_smooth_valid[2] = {};
uint32_t g_smooth_surface_id[2] = {};
float g_smooth_u[2] = {0.5f, 0.5f};
float g_smooth_v[2] = {0.5f, 0.5f};
ULONGLONG g_click_lock_until_ms[2] = {};

// Engine mouse bridge state (driven by g_primary_hand).
bool g_vr_lmb_owned = false;    // we set bit 0 of g_MouseButtonMask
bool g_prev_lmb_down = false;   // for 2D widget edge synthesis (g_MouseInput +0x30)
bool g_prev_mouse_valid = false;
int32_t g_prev_px = 0, g_prev_py = 0;
int32_t g_prev_hovered = 0;

// Published snapshot (update thread writes, render thread reads).
SRWLOCK g_lock = SRWLOCK_INIT;
Result g_published{};

// Window stats.
std::atomic<uint32_t> g_frames_active{0}, g_frames_hit{0}, g_clicks{0}, g_hovered_frames{0};

struct HandHit {
    bool valid_pose = false;
    bool hit = false;
    int surface_idx = -1;
    float t = 1e30f;
    Vec3 origin{};
    Vec3 dir{};
    float u = 0.5f, v = 0.5f;
};

HandHit raycast_hand(const tracking::Pose &aim, int hand)
{
    HandHit best;
    if ((aim.flags & tracking::kValid) != tracking::kValid) return best;
    best.valid_pose = true;
    best.dir = math::rotate(aim.rot, Vec3{0.0f, 0.0f, -1.0f});
    best.origin = aim.pos + best.dir * kBeamOriginOffset;

    for (int i = 0; i < g_surface_count; i++) {
        const Surface &s = g_surfaces[i];
        if ((s.hand_mask & (1u << hand)) == 0) continue;
        const Vec3 normal = -s.forward;
        const float denom = math::dot(best.dir, normal);
        if (denom >= -1e-4f) continue;
        const float t = math::dot(s.center - best.origin, normal) / denom;
        if (!(t > 0.02f && t < 12.0f) || t >= best.t) continue;
        const Vec3 h = best.origin + best.dir * t;
        const Vec3 rel = h - s.center;
        const float u = math::dot(rel, s.right) / (2.0f * s.half_w) + 0.5f;
        const float v = 0.5f - math::dot(rel, s.up) / (2.0f * s.half_h);
        if (u >= 0.0f && u <= 1.0f && v >= 0.0f && v <= 1.0f) {
            best.hit = true;
            best.surface_idx = i;
            best.t = t;
            best.u = u;
            best.v = v;
        }
    }
    return best;
}

void release_vr_lmb()
{
    if (g_vr_lmb_owned) {
        game::g_MouseButtonMask::set(game::g_MouseButtonMask::get() & ~1u);
        g_vr_lmb_owned = false;
    }
    g_prev_lmb_down = false;
    g_prev_mouse_valid = false;
    g_prev_hovered = 0;
}

void publish(const Result &r)
{
    AcquireSRWLockExclusive(&g_lock);
    g_published = r;
    ReleaseSRWLockExclusive(&g_lock);
}

}  // namespace

void begin_frame()
{
    g_surface_count = 0;
}

void add_surface(const Surface &s)
{
    if (g_surface_count < kMaxSurfaces) {
        g_surfaces[g_surface_count++] = s;
    }
}

bool update(float dt, ULONGLONG now_ms)
{
    const bool any = g_surface_count > 0;
    if (any && !g_was_active) {
        // Entering interactive UI: disarm both triggers until released so a
        // trigger held across the transition doesn't click immediately.
        for (int h = 0; h < 2; h++) {
            g_trigger_armed[h] = false;
            g_trigger_down[h] = false;
            g_smooth_valid[h] = false;
        }
    }
    g_was_active = any;
    g_active_flag.store(any, std::memory_order_release);

    Result res{};
    res.active = any;
    res.primary_hand = g_primary_hand;

    if (!any) {
        release_vr_lmb();
        g_smooth_valid[0] = g_smooth_valid[1] = false;
        publish(res);
        return false;
    }

    g_frames_active.fetch_add(1, std::memory_order_relaxed);

    tracking::Located loc{};
    if (!tracking::latest_located(&loc)) {
        release_vr_lmb();
        g_smooth_valid[0] = g_smooth_valid[1] = false;
        publish(res);
        return false;
    }

    // Raycast, trigger-hysteresis, and smooth both hands independently.
    const int aim_idx[2] = {tracking::kAimLeft, tracking::kAimRight};
    HandHit hits[2];
    bool trig_pressed[2] = {};
    for (int h = 0; h < 2; h++) {
        const float val = tracking::action(tracking::Action::kFire, h);
        if (!g_trigger_armed[h]) {
            if (val < kFireRelease) g_trigger_armed[h] = true;
            g_trigger_down[h] = false;
        } else {
            const bool was = g_trigger_down[h];
            g_trigger_down[h] = was ? (val > kFireRelease) : (val > kFirePress);
            trig_pressed[h] = g_trigger_down[h] && !was;
        }

        hits[h] = raycast_hand(loc.pose[aim_idx[h]], h);
        HandResult &hr = res.hand[h];
        hr.has_ray = hits[h].valid_pose;
        hr.hit = hits[h].hit;
        hr.ray_origin = hits[h].origin;
        hr.trigger_down = hits[h].hit && g_trigger_down[h];
        hr.trigger_pressed = hits[h].hit && trig_pressed[h];

        if (hits[h].hit) {
            const Surface &surf = g_surfaces[hits[h].surface_idx];
            hr.hit_surface_id = surf.id;
            if (trig_pressed[h]) {
                g_click_lock_until_ms[h] = now_ms + kClickLockMs;
                g_clicks.fetch_add(1, std::memory_order_relaxed);
            }
            if (!g_smooth_valid[h] || g_smooth_surface_id[h] != surf.id) {
                g_smooth_u[h] = hits[h].u;
                g_smooth_v[h] = hits[h].v;
                g_smooth_surface_id[h] = surf.id;
                g_smooth_valid[h] = true;
            } else {
                const float du = hits[h].u - g_smooth_u[h];
                const float dv = hits[h].v - g_smooth_v[h];
                const float dist = std::sqrt(du * du + dv * dv);
                if (!(now_ms < g_click_lock_until_ms[h] && dist < kClickLockUv)) {
                    const float speed = dist / std::fmax(dt, 1e-3f);
                    const float cutoff = std::clamp(8.0f + speed * 40.0f, 8.0f, 60.0f);
                    const float a = 1.0f - std::exp(-dt * cutoff);
                    g_smooth_u[h] += du * a;
                    g_smooth_v[h] += dv * a;
                }
            }
            hr.cursor_u = std::clamp(g_smooth_u[h], 0.0f, 1.0f);
            hr.cursor_v = std::clamp(g_smooth_v[h], 0.0f, 1.0f);
            hr.ray_end = surf.center + surf.right * ((hr.cursor_u - 0.5f) * 2.0f * surf.half_w) +
                         surf.up * ((0.5f - hr.cursor_v) * 2.0f * surf.half_h);
        } else {
            g_smooth_valid[h] = false;
            if (hits[h].valid_pose) hr.ray_end = hits[h].origin + hits[h].dir * kBeamMissLen;
        }
    }

    // Primary hand selection for the engine's single mouse pipeline:
    // pulling trigger on the other hand switches immediately (zero smoothing
    // jump since both hands are already smoothed independently).
    const int other = 1 - g_primary_hand;
    if (trig_pressed[other] && hits[other].hit) {
        g_primary_hand = other;
    } else if (!hits[g_primary_hand].hit && hits[other].hit) {
        g_primary_hand = other;
    } else if (!hits[g_primary_hand].valid_pose && hits[other].valid_pose) {
        g_primary_hand = other;
    }
    res.primary_hand = g_primary_hand;

    // ---- Engine mouse bridge (driven by primary_hand) ----
    bool notify_move = false;
    const HandHit &cur_hit = hits[g_primary_hand];
    const HandResult &cur = res.hand[g_primary_hand];
    if (cur.hit) {
        const Surface &surf = g_surfaces[cur_hit.surface_idx];
        g_frames_hit.fetch_add(1, std::memory_order_relaxed);

        // Map surface (u, v) into its 1920x1080 HUD layout pixel rect.
        const float fx = surf.gui_x1 + cur.cursor_u * (surf.gui_x2 - surf.gui_x1);
        const float fy = surf.gui_y1 + cur.cursor_v * (surf.gui_y2 - surf.gui_y1);
        const int32_t px = std::clamp((int32_t)(fx + 0.5f), 0, (int32_t)hud::kLayoutW - 1);
        const int32_t py = std::clamp((int32_t)(fy + 0.5f), 0, (int32_t)hud::kLayoutH - 1);
        game::g_MousePosX::set(px);
        game::g_MousePosY::set(py);

        // Scaleform Flash button mask (bit 0 = LMB).
        if (cur.trigger_down) {
            game::g_MouseButtonMask::set(game::g_MouseButtonMask::get() | 1u);
            g_vr_lmb_owned = true;
        } else if (g_vr_lmb_owned) {
            game::g_MouseButtonMask::set(game::g_MouseButtonMask::get() & ~1u);
            g_vr_lmb_owned = false;
        }

        // Engine 2D widgets (mrxguidialogbox, mrxguinumericbox):
        //   - Notify Input_UpdateMouse to post "OnMouseMove" whenever the
        //     cursor moves or g_HoveredWidgetId changes (Lua hover handlers
        //     read GetWidgetHighlightId on "OnMouseMove").
        //   - Synthesize LMB edge into g_MouseInput +0x30 (when physical LMB
        //     is idle) for PlayerModePdaMenu_UpdateControls click detection.
        const int32_t hovered = game::g_HoveredWidgetId::get();
        if (hovered != 0) g_hovered_frames.fetch_add(1, std::memory_order_relaxed);
        notify_move = !g_prev_mouse_valid || px != g_prev_px || py != g_prev_py || hovered != g_prev_hovered;

        uint8_t *const mouse = game::g_MouseInput::get();
        if (mouse != nullptr && mouse[game::mouse_input::kButtonLmb] == 0) {
            if (cur.trigger_down && !g_prev_lmb_down) mouse[game::mouse_input::kButtonLmb] = 1;
            else if (cur.trigger_down && g_prev_lmb_down) mouse[game::mouse_input::kButtonLmb] = 3;
            else if (!cur.trigger_down && g_prev_lmb_down) mouse[game::mouse_input::kButtonLmb] = 2;
        }
        g_prev_px = px;
        g_prev_py = py;
        g_prev_hovered = hovered;
        g_prev_mouse_valid = true;
        g_prev_lmb_down = cur.trigger_down;
    } else {
        release_vr_lmb();
    }

    publish(res);
    return notify_move;
}

bool active()
{
    return g_active_flag.load(std::memory_order_acquire);
}

void latest(Result *out)
{
    AcquireSRWLockShared(&g_lock);
    *out = g_published;
    ReleaseSRWLockShared(&g_lock);
}

void report_window()
{
    const uint32_t act = g_frames_active.exchange(0);
    const uint32_t hits = g_frames_hit.exchange(0);
    const uint32_t clicks = g_clicks.exchange(0);
    const uint32_t hov = g_hovered_frames.exchange(0);
    if (act == 0) return;
    MC2VR_LOG("ui_pointer: active=%u hit=%u clicks=%u hovered2d=%u", act, hits, clicks, hov);
}

}  // namespace mc2vr::ui_pointer
