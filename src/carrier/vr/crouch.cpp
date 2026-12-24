// The physical crouch — see crouch.hpp.

#include "vr/crouch.hpp"

#include <atomic>

#include "hooks/frame_tick.hpp"
#include "log.hpp"
#include "vr/controls.hpp"
#include "vr/full_body.hpp"

namespace mc2vr::crouch {

namespace {

// The head's top above the eyes (character space; rest: eyes 1.708 m, the top
// of the head ~1.82 m).
constexpr float kHeadAboveEyes = 0.12f;
// Crouch once the head's top is within kHeadBuffer above the crouch capsule's
// top (it "contains" the head, with room for comfort: 1.10 m -> head 1.30 m);
// stand once it is kHysteresis past that (1.35 m), so head jitter at the
// switch doesn't flicker the stance.
constexpr float kHeadBuffer = 0.20f, kHysteresis = 0.05f;
constexpr int kLevels = 2;  // standing, crouch (the base game's two stance capsules)
int g_level = 0;

// The stock standing aim height (1.6 m) below the standing eyes (1.708 m),
// and the stock lowest (swimming).
constexpr float kAimBelowEyes = 0.108f, kAimMin = 0.3f;
// The head height for aim_height: the player's human, its eye height
// (character space), the frame it was sampled (update thread writes, any reads).
std::atomic<uint32_t> g_aim_human{0};
std::atomic<float> g_aim_eye{0.0f};
std::atomic<uint64_t> g_aim_frame{0};
constexpr uint64_t kAimStaleFrames = 2;
std::atomic<uint32_t> g_aim_calls{0}, g_aim_applied{0};
std::atomic<float> g_aim_last{0.0f};

struct Window {
    uint64_t live = 0;          // frames VR decided
    uint64_t level_hist[kLevels] = {};
    uint32_t downs = 0, ups = 0;  // VR level changes
    uint32_t sprint_offs = 0;     // sprints ended there
    float tops[kLevels] = {};     // the capsule heights last used
    uint64_t overridden = 0;    // frames the stock request (0/1) differed from VR's
    uint64_t stock_hist[4] = {};  // stock requests seen (3 = other)
    uint32_t stock_changes = 0;
    uint64_t tried = 0, blocked = 0;  // switch attempts / refused (retried next frame)
    uint32_t switches = 0;
    uint32_t once = 0, force_stand = 0, bone_pose = 0;
    uint32_t once_index_last = 0;
    bool once_check_last = false;
    uint64_t airborne_pending = 0;  // frames a change waited for the ground
    uint64_t stance_hist[8] = {};   // +0x414 after the update
    float eye_min = 99.0f, eye_max = 0.0f;
    float speeds[3] = {};
};
Window w;
uint32_t g_last_stock = 0;

}  // namespace

Stance stance(uint32_t human, uint32_t stock, const float tops[2])
{
    Stance out;
    out.request = stock;
    out.shape = stock == 1 ? 1u : stock == 2 ? 2u : 0u;
    full_body::StageFrame sf;
    if (!full_body::stage_frame(&sf)) {
        g_level = 0;
        return out;
    }
    const float eye = sf.head.pos.y * sf.scale;
    g_aim_human.store(human, std::memory_order_relaxed);
    g_aim_eye.store(eye, std::memory_order_relaxed);
    g_aim_frame.store(hooks::frame_count(), std::memory_order_release);
    if (stock == 2) {
        g_level = 0;
        return out;
    }
    if (eye < w.eye_min) w.eye_min = eye;
    if (eye > w.eye_max) w.eye_max = eye;
    for (int i = 0; i < kLevels; i++) w.tops[i] = tops[i];

    // The crouch capsule once it (with the buffer) holds the head.
    const float head = eye + kHeadAboveEyes;
    const float enter = tops[1] + kHeadBuffer;
    if (!(tops[1] > 0.0f)) {
        g_level = 0;
    } else if (g_level == 0 && head <= enter) {
        g_level = 1;
        w.downs++;
    } else if (g_level == 1 && head > enter + kHysteresis) {
        g_level = 0;
        w.ups++;
    }
    out.vr = true;
    out.shape = (uint32_t)g_level;
    out.request = (uint32_t)g_level;  // the stock request: crouch brings the stock walk cap

    // Crouched: the sprint ends, through the sprint toggle's own path, every
    // frame, so it stays off until the next click after standing up.
    if (g_level == 1 && controls::end_sprint()) w.sprint_offs++;
    w.live++;
    w.level_hist[g_level]++;
    if (out.request != stock) w.overridden++;
    return out;
}

void aim_height(uint32_t handle, float *height)
{
    if (handle == 0 || handle != g_aim_human.load(std::memory_order_relaxed)) return;
    g_aim_calls.fetch_add(1, std::memory_order_relaxed);
    if (hooks::frame_count() - g_aim_frame.load(std::memory_order_acquire) > kAimStaleFrames) return;
    const float h = g_aim_eye.load(std::memory_order_relaxed) - kAimBelowEyes;
    *height = h > kAimMin ? h : kAimMin;
    g_aim_applied.fetch_add(1, std::memory_order_relaxed);
    g_aim_last.store(*height, std::memory_order_relaxed);
}

void on_stance_update(const StanceUpdate &u)
{
    w.stock_hist[u.stock < 3 ? u.stock : 3]++;
    if (u.stock != g_last_stock) {
        w.stock_changes++;
        g_last_stock = u.stock;
    }
    if (!u.on_ground && u.request != u.stance) w.airborne_pending++;
    if (u.tried) {
        w.tried++;
        if (u.switched) w.switches++;
        else w.blocked++;
    }
    if (u.once) {
        w.once++;
        w.once_index_last = u.once_index;
        w.once_check_last = u.once_check;
    }
    if (u.force_stand) w.force_stand++;
    if (u.bone_pose != 0) w.bone_pose++;
    w.stance_hist[u.stance < 8 ? u.stance : 7]++;
    for (int i = 0; i < 3; i++) w.speeds[i] = u.speeds[i];
}

void report_window()
{
    const Window win = w;
    w = Window{};
    w.eye_min = 99.0f;
    const uint64_t frames = win.stock_hist[0] + win.stock_hist[1] + win.stock_hist[2] + win.stock_hist[3];
    if (frames == 0) return;
    MC2VR_LOG("crouch: vr | live=%llu standing/crouch %llu/%llu (downs %u ups %u) eye %.2f..%.2f m | capsules "
              "%.2f/%.2f m: crouch at head top <= %.2f m, stand at > %.2f m (head = eye + %.2f) | sprints ended %u | "
              "stock overridden %llu",
              (unsigned long long)win.live, (unsigned long long)win.level_hist[0],
              (unsigned long long)win.level_hist[1], win.downs, win.ups,
              (double)(win.live != 0 ? win.eye_min : 0.0f), (double)win.eye_max, (double)win.tops[0],
              (double)win.tops[1], (double)(win.tops[1] + kHeadBuffer),
              (double)(win.tops[1] + kHeadBuffer + kHysteresis), (double)kHeadAboveEyes, win.sprint_offs,
              (unsigned long long)win.overridden);
    MC2VR_LOG("crouch: npc aim | player tracks set %u, from the head %u (last %.2f m above the feet)",
              g_aim_calls.exchange(0), g_aim_applied.exchange(0), (double)g_aim_last.load());
    MC2VR_LOG("crouch: engine | frames=%llu stock request 0/1/2/other %llu/%llu/%llu/%llu (changes %u) | switches %u "
              "tried %llu blocked %llu, waiting for ground %llu | one-shot %u (last index %u check %d) force-stand %u "
              "bone pose %u | stance 0..6 %llu/%llu/%llu/%llu/%llu/%llu/%llu | walk speed by request %.2f/%.2f/%.2f",
              (unsigned long long)frames, (unsigned long long)win.stock_hist[0], (unsigned long long)win.stock_hist[1],
              (unsigned long long)win.stock_hist[2], (unsigned long long)win.stock_hist[3], win.stock_changes,
              win.switches, (unsigned long long)win.tried, (unsigned long long)win.blocked,
              (unsigned long long)win.airborne_pending, win.once, win.once_index_last, win.once_check_last ? 1 : 0,
              win.force_stand, win.bone_pose, (unsigned long long)win.stance_hist[0],
              (unsigned long long)win.stance_hist[1], (unsigned long long)win.stance_hist[2],
              (unsigned long long)win.stance_hist[3], (unsigned long long)win.stance_hist[4],
              (unsigned long long)win.stance_hist[5], (unsigned long long)win.stance_hist[6], (double)win.speeds[0],
              (double)win.speeds[1], (double)win.speeds[2]);
}

}  // namespace mc2vr::crouch
