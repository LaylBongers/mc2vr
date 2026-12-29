// VR interactions, the core — see interaction.hpp. Engine-agnostic: no game
// types or calls here (the game side is interaction_game.cpp).

#include "vr/interaction.hpp"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstring>

#include "log.hpp"
#include "window_report.hpp"

namespace mc2vr::interaction {

namespace {

using math::Vec3;

constexpr int kMaxProviders = 4;
constexpr int kMaxKinds = 8;

// The hands' own state, across frames.
struct HandState {
    bool grab;      // the grab action held (hysteresis)
    bool fire;      // fire as delivered to the hold last frame
    bool armed;     // fire may go down: the trigger opened since the hold changed, a suspension or reactivation
    Hold hold;      // the hold fire was last delivered for (its edges; a release edge on deactivation)
    Prompt prompt;  // its prompt and the frame it appeared (the newest one is shown)
    uint64_t since;
};
HandState g_hand[kHands] = {};
bool g_was_active = false;  // the previous step was active (else the next active one seeds the hands)

// The claimable buttons' own state, across frames.
struct ButtonCore {
    bool down;   // held last step (the edges)
    bool taken;  // the current press is a claimer's (until the release frame has passed)
};
ButtonCore g_button[kButtons][kHands] = {};

// This gather's claims (all providers'), before the choice per button.
constexpr int kMaxClaims = 8;
Claim g_claims[kMaxClaims];
int g_n_claims = 0;

Result g_result{};
Provider *const *g_providers = nullptr;
int g_n_providers = 0;
uint32_t g_served = 0;  // bit i: providers[i] takes part this step (the frame is active and it serves the situation)
Frame g_off;            // this step's frame as an unserved provider sees it (active false)

bool served(int i) { return (g_served >> i) & 1u; }
bool served(const Provider *p);
// The step's frame as provider i sees it.
const Frame &frame_for(const Frame &f, int i) { return served(i) ? f : g_off; }

// A hand the game or a provider keeps from grabbing: no candidate, no prompt,
// its palm doesn't count for the rings.
bool grab_blocked(const Frame &f, int h)
{
    return g_result.hand[h].suspended.on() || !(f.enabled & kActionGrab);
}

// Window stats (update thread; logged from step when the poller asks).
struct Window {
    uint32_t presses[kHands], releases[kHands], ignored[kHands], nothing;
    float nearest_miss;  // closest grab point beyond reach at a press that activated nothing (m), 0 = none
    const char *nearest_kind;
    uint32_t activations[kHands];
    uint32_t prompt_frames[kMaxProviders][kMaxKinds];
    uint32_t active_frames, suspended_frames[kHands], fire_held_unarmed[kHands];
    uint32_t grab_disabled_frames, fire_disabled_frames, gated_presses[kHands], fire_held_disabled[kHands];
    uint32_t button_claimed[kButtons], button_stock[kButtons], button_gated[kButtons], claim_frames[kButtons];
    uint32_t aim_frames[kHands];
};
WindowReport<Window> g_window;
Window &w = g_window.w;

// Overflow of a fixed table: logged once per table.
void overflow_once(bool &logged, const char *what, const char *detail)
{
    if (logged) return;
    logged = true;
    MC2VR_LOG("interaction: %s overflow (%s); the rest is dropped (logged once)", what, detail);
}
bool g_over_items = false, g_over_providers = false, g_over_kinds = false, g_over_claims = false;

int provider_index(const Provider *p)
{
    for (int i = 0; i < g_n_providers; i++) {
        if (g_providers[i] == p) return i;
    }
    return -1;
}

bool served(const Provider *p)
{
    const int i = provider_index(p);
    return i >= 0 && served(i);
}

const char *kind_name(const Provider *p, uint16_t kind)
{
    char buf[32];
    const char *s = p != nullptr ? p->describe(Text::kKind, kind, 0, buf, sizeof buf) : nullptr;
    // Kind names are static strings by contract; a buffered one isn't kept.
    return s != nullptr && s != buf ? s : "?";
}

// One provider's pass publishes into the result.
class Collector final : public Publisher {
public:
    Provider *provider = nullptr;
    bool discard = false;  // inactive frame: the pass runs, nothing is taken
    void add(const Interactable &item) override
    {
        if (discard) return;
        if (g_result.count >= kMaxItems) {
            overflow_once(g_over_items, "interactables", provider->name());
            return;
        }
        Interactable &it = g_result.items[g_result.count++];
        it = item;
        it.provider = provider;
        it.palm_dist = -1.0f;
        for (bool &a : it.active) a = false;
    }
    void hold(int hand, uint16_t kind, uint32_t id, uint16_t prompt_kind, uint32_t prompt_target) override
    {
        if (discard || hand < 0 || hand >= kHands) return;
        Result::Hand &rh = g_result.hand[hand];
        if (!rh.held.empty()) return;  // the first provider claiming the hand wins
        rh.held = {provider, kind, id};
        rh.release = prompt_kind != 0 ? Prompt{provider, prompt_kind, prompt_target} : Prompt{};
    }
    void label(int hand, uint16_t label_kind, uint32_t label_target) override
    {
        if (discard || hand < 0 || hand >= kHands) return;
        Result::Hand &rh = g_result.hand[hand];
        if (rh.held.provider != provider || label_kind == 0) return;  // only on its own hold
        rh.label = Prompt{provider, label_kind, label_target};
    }
    void suspend(uint8_t hands, Suspension why, const char *text) override
    {
        if (discard || why == Suspension::kNone) return;
        for (int h = 0; h < kHands; h++) {
            if ((hands & (1u << h)) && !g_result.hand[h].suspended.on()) g_result.hand[h].suspended = {why, text};
        }
    }
    void claim(const Claim &c) override
    {
        if (discard || static_cast<int>(c.button) >= kButtons) return;
        if (g_n_claims >= kMaxClaims) {
            overflow_once(g_over_claims, "claims", provider->name());
            return;
        }
        Claim &k = g_claims[g_n_claims++];
        k = c;
        k.provider = provider;
    }
    void aim(int hand, const Aim &a) override
    {
        if (discard || hand < 0 || hand >= kHands || !a.on) return;
        if (!g_result.hand[hand].aim.on) g_result.hand[hand].aim = a;
    }
};

// The empty hand's candidate: the highest priority among the items its test
// accepts, then the nearest grab point (publish order breaks a tie).
int choose(int h)
{
    int best = -1;
    for (int i = 0; i < g_result.count; i++) {
        const Interactable &it = g_result.items[i];
        if (!it.hand[h].ok) continue;
        if (best < 0) {
            best = i;
            continue;
        }
        const Interactable &b = g_result.items[best];
        if (it.priority > b.priority || (it.priority == b.priority && it.hand[h].dist >= 0.0f &&
                                         (b.hand[h].dist < 0.0f || it.hand[h].dist < b.hand[h].dist))) {
            best = i;
        }
    }
    return best;
}

// The providers' state pass: interactables, holds, release previews and
// suspensions, then each item's nearest unblocked palm and the hands'
// candidates. Unserved providers (and every provider on inactive frames):
// the pass runs, nothing is taken.
void gather(const Frame &f)
{
    g_result.count = 0;
    g_n_claims = 0;
    for (Result::Hand &rh : g_result.hand) {
        rh.held = Hold{};
        rh.release = Prompt{};
        rh.label = Prompt{};
        rh.suspended = Suspend{};
        rh.candidate = -1;
        rh.aim = Aim{};
    }
    for (auto &per_hand : g_result.button) {
        for (Result::ButtonState &bs : per_hand) {
            bs.claimed = false;
            bs.claim = Claim{};
        }
    }
    Collector c;
    for (int i = 0; i < g_n_providers; i++) {
        c.provider = g_providers[i];
        c.discard = !served(i);
        g_providers[i]->update(frame_for(f, i), c);
    }
    if (g_served == 0) return;
    for (int i = 0; i < g_result.count; i++) {
        Interactable &it = g_result.items[i];
        for (int h = 0; h < kHands; h++) {
            if (!it.has_point || !f.hand[h].palm_ok || grab_blocked(f, h)) continue;
            const float d = math::distance(it.point, f.hand[h].palm);
            if (it.palm_dist < 0.0f || d < it.palm_dist) it.palm_dist = d;
        }
    }
    for (int h = 0; h < kHands; h++) {
        Result::Hand &rh = g_result.hand[h];
        if (grab_blocked(f, h)) rh.release = Prompt{};
        rh.candidate = rh.held.empty() && !grab_blocked(f, h) ? choose(h) : -1;
        if (rh.candidate >= 0) g_result.items[rh.candidate].active[h] = true;
        if (rh.suspended.on()) rh.aim = Aim{};
    }
    // Each (button, hand)'s claim: the highest priority (publish order
    // breaks a tie) among the claims for that hand, unless it's suspended.
    for (int i = 0; i < g_n_claims; i++) {
        const Claim &c = g_claims[i];
        if (c.hand < 0 || c.hand >= kHands || g_result.hand[c.hand].suspended.on()) continue;
        Result::ButtonState &bs = g_result.button[static_cast<int>(c.button)][c.hand];
        if (bs.claimed && c.priority <= bs.claim.priority) continue;
        bs.claimed = true;
        bs.claim = c;
    }
}

const char *hold_text(const Hold &hold, char *buf, size_t n)
{
    if (hold.empty()) return "empty";
    snprintf(buf, n, "holding %s %08X", kind_name(hold.provider, hold.kind), hold.id);
    return buf;
}

// The providers' notes on the hand (e.g. its slot zone), " | "-separated.
void hand_notes(int h, char *out, size_t n)
{
    size_t len = 0;
    out[0] = 0;
    for (int i = 0; i < g_n_providers && len + 4 < n; i++) {
        char note[192];
        const char *s = g_providers[i]->describe(Text::kHand, 0, (uint32_t)h, note, sizeof note);
        if (s == nullptr || s[0] == 0) continue;
        const int k = snprintf(out + len, n - len, " | %s", s);
        if (k > 0) len += (size_t)k < n - len ? (size_t)k : n - len - 1;
    }
}

// A press that activated nothing: the nearest grab point of each kind beyond
// reach (reach tuning), into out; the window keeps the nearest overall.
void describe_misses(int h, char *out, size_t n)
{
    struct Miss {
        const Interactable *it;
    } nearest[kMaxItems];
    int kinds = 0;
    for (int i = 0; i < g_result.count; i++) {
        const Interactable &it = g_result.items[i];
        if (it.hand[h].dist < 0.0f || it.reach <= 0.0f) continue;
        int k = 0;
        while (k < kinds && !(nearest[k].it->provider == it.provider && nearest[k].it->kind == it.kind)) k++;
        if (k == kinds) nearest[kinds++].it = &it;
        else if (it.hand[h].dist < nearest[k].it->hand[h].dist) nearest[k].it = &it;
        if (w.nearest_miss == 0.0f || it.hand[h].dist < w.nearest_miss) {
            w.nearest_miss = it.hand[h].dist;
            w.nearest_kind = kind_name(it.provider, it.kind);
        }
    }
    size_t len = 0;
    out[0] = 0;
    for (int k = 0; k < kinds && len + 4 < n; k++) {
        const Interactable &it = *nearest[k].it;
        const int m = snprintf(out + len, n - len, "%s%s %08X %.2f m (reach %.2f)", k ? ", " : "",
                               kind_name(it.provider, it.kind), it.id, it.hand[h].dist, it.reach);
        if (m > 0) len += (size_t)m < n - len ? (size_t)m : n - len - 1;
    }
    if (kinds == 0) snprintf(out, n, "none measured");
}

// One hand's grab edge; true if it changed what any hand holds.
bool grip(const Frame &f, int h)
{
    HandState &st = g_hand[h];
    const bool was = st.grab;
    st.grab = was ? f.hand[h].grab > kGrabOpen : f.hand[h].grab > kGrabClose;
    if (st.grab == was) return false;
    const Result::Hand &rh = g_result.hand[h];
    char held[48], notes[256];
    hold_text(rh.held, held, sizeof held);
    hand_notes(h, notes, sizeof notes);
    if (!st.grab) {
        // A release goes to the holder, suspended or not.
        w.releases[h]++;
        MC2VR_LOG("interaction: %s grip release (%s)%s | frame %llu", hand_name(h), held, notes,
                  (unsigned long long)f.number);
        if (rh.held.empty()) return false;
        const Hold hold = rh.held;
        hold.provider->release(f, h, hold);
        return true;
    }
    if (rh.suspended.on()) {
        w.ignored[h]++;
        MC2VR_LOG("interaction: %s grip press ignored: %s | frame %llu", hand_name(h), rh.suspended.text,
                  (unsigned long long)f.number);
        return false;
    }
    if (!(f.enabled & kActionGrab)) {
        w.gated_presses[h]++;
        MC2VR_LOG("interaction: %s grip press ignored: grab disabled by the game (%s) | frame %llu", hand_name(h),
                  f.gating != nullptr ? f.gating : "?", (unsigned long long)f.number);
        return false;
    }
    w.presses[h]++;
    if (!rh.held.empty()) {
        MC2VR_LOG("interaction: %s grip press (%s)%s | frame %llu", hand_name(h), held, notes,
                  (unsigned long long)f.number);
        return false;
    }
    if (rh.candidate < 0) {
        char misses[256];
        describe_misses(h, misses, sizeof misses);
        w.nothing++;
        MC2VR_LOG("interaction: %s grip press (empty) -> nothing in reach (nearest: %s)%s | frame %llu", hand_name(h),
                  misses, notes, (unsigned long long)f.number);
        return false;
    }
    const Interactable item = g_result.items[rh.candidate];
    w.activations[h]++;
    MC2VR_LOG("interaction: %s grip press (empty) -> %s %08X (priority %d, %.2f m)%s | frame %llu", hand_name(h),
              kind_name(item.provider, item.kind), item.id, item.priority, item.hand[h].dist, notes,
              (unsigned long long)f.number);
    item.provider->activate(f, h, item);
    return true;
}

// One hand's fire for what it holds; true if the hold changed a hold.
bool fire(const Frame &f, int h)
{
    HandState &st = g_hand[h];
    const Result::Hand &rh = g_result.hand[h];
    const bool raw = f.hand[h].fire_down;
    if (!(rh.held == st.hold)) {
        // A new hold (grab, draw, support, or the engine's doing): its fire
        // starts up and waits for a fresh press. The old hold's trigger was
        // let go by its release (Provider::release).
        st.hold = rh.held;
        st.fire = false;
        st.armed = false;
    }
    // Suspended or disabled by the game: fire reads as released (a held
    // trigger gets its release edge) and waits for a fresh press after.
    const bool gated = !(f.enabled & kActionFire);
    if (rh.suspended.on() || gated) st.armed = false;
    else if (!raw) st.armed = true;
    const bool down = raw && st.armed;
    if (raw && !down && !rh.held.empty()) {
        if (gated) w.fire_held_disabled[h]++;
        else w.fire_held_unarmed[h]++;
    }
    const HandInput in{{down, down && !st.fire, !down && st.fire}, f.hand[h].fire};
    st.fire = down;
    g_result.hand[h].fire = down;
    return !rh.held.empty() && rh.held.provider->hold_update(f, h, rh.held, in);
}

// The claimable buttons' edges, per hand; true if a press changed what a
// hand holds. A press of hand h's button goes to the winning claim for that
// hand (taken through to its release), else it is the stock command's; the
// game's gate for the button (kButtonAction) keeps claims from taking it.
bool buttons(const Frame &f)
{
    bool changed = false;
    for (int b = 0; b < kButtons; b++) {
      for (int h = 0; h < kHands; h++) {
        ButtonCore &bc = g_button[b][h];
        Result::ButtonState &bs = g_result.button[b][h];
        const bool down = f.button[b][h];
        const bool pressed = down && !bc.down;
        if (!down && !bc.down) bc.taken = false;  // the release frame has passed
        bc.down = down;
        bs.down = down;
        if (bs.claimed) w.claim_frames[b]++;
        if (!pressed) {
            bs.taken = bc.taken;
            continue;
        }
        const char *name = button_name(static_cast<Button>(b));
        if (!bs.claimed) {
            bc.taken = false;
            w.button_stock[b]++;
            MC2VR_LOG("interaction: %s %s press -> no claim: the game's | frame %llu", hand_name(h), name,
                      (unsigned long long)f.number);
        } else if (!(f.enabled & kButtonAction[b])) {
            bc.taken = false;
            w.button_gated[b]++;
            MC2VR_LOG("interaction: %s %s press -> not taken: disabled by the game (%s); claim was %s %s %08X | frame "
                      "%llu",
                      hand_name(h), name, f.gating != nullptr ? f.gating : "?", bs.claim.provider->name(),
                      kind_name(bs.claim.provider, bs.claim.kind), bs.claim.id, (unsigned long long)f.number);
        } else {
            bc.taken = true;
            w.button_claimed[b]++;
            const Claim c = bs.claim;
            MC2VR_LOG("interaction: %s %s press -> taken by %s %s %08X (priority %d) | frame %llu", hand_name(h), name,
                      c.provider->name(), kind_name(c.provider, c.kind), c.id, c.priority, (unsigned long long)f.number);
            changed |= c.provider->press(f, c);
        }
        bs.taken = bc.taken;
      }
    }
    return changed;
}

// ---- grab indicators ----
// Single writer (the update thread, end of step), any reader: a seqlock.
std::atomic<uint32_t> g_ind_seq{0};
Indicators g_ind;     // guarded by g_ind_seq
Indicators g_ind_build;  // the writer's scratch

// Merge distance for two hands highlighting the same item at one spot.
constexpr float kIndicatorMerge = 0.01f;

void add_indicator(Indicators &out, const Vec3 &p, uint8_t hands, float alpha,
                   IndicatorKind kind = IndicatorKind::kRing)
{
    if (out.count >= kMaxIndicators) return;
    out.ring[out.count].point = p;
    out.ring[out.count].hands = hands;
    out.ring[out.count].alpha = alpha;
    out.ring[out.count].kind = kind;
    out.count++;
}

// The aim indicator's points: kAimDots along the release direction from the
// release point, kAimDotSpacing apart. The one place a trajectory preview
// would replace (the same Aim: lay the points along the arc instead).
int aim_points(const Aim &a, Vec3 *out)
{
    Vec3 dir;
    if (!math::normalize(a.velocity, &dir, 1e-4f)) return 0;
    for (int i = 0; i < kAimDots; i++) out[i] = a.origin + dir * (kAimDotSpacing * (float)(i + 1));
    return kAimDots;
}

// Opacity by the nearest palm's distance: 1 within kIndicatorRange, fading
// in linearly from kIndicatorFadeRange.
float indicator_alpha(float palm_dist)
{
    if (palm_dist <= kIndicatorRange) return 1.0f;
    const float t = (kIndicatorFadeRange - palm_dist) / (kIndicatorFadeRange - kIndicatorRange);
    return t <= 0.0f ? 0.0f : (t >= 1.0f ? 1.0f : t);
}

bool is_held(const Interactable &it)
{
    for (const Result::Hand &rh : g_result.hand) {
        if (rh.held.provider == it.provider && rh.held.kind == it.kind && rh.held.id == it.id) return true;
    }
    return false;
}

// The result's indicator set, published for the render thread.
void publish_indicators()
{
    Indicators &b = g_ind_build;
    b.frame = g_result.frame;
    b.published = std::chrono::steady_clock::now().time_since_epoch().count();
    b.count = 0;
    for (int i = 0; i < g_result.count; i++) {
        const Interactable &it = g_result.items[i];
        // An item a hand holds (the support point while gripped) isn't offered.
        if (!Result::in_range(it) || is_held(it)) continue;
        Vec3 p[kHands];
        uint8_t act = 0;
        for (int h = 0; h < kHands; h++) {
            if (!it.active[h]) continue;
            act |= (uint8_t)(1u << h);
            p[h] = it.hand[h].has_point ? it.hand[h].point : it.point;
        }
        if (act == 0 && it.indicator_when_active) continue;  // only shown while it would activate
        const float alpha = act != 0 ? 1.0f : indicator_alpha(it.palm_dist);
        if (alpha <= 0.0f) continue;
        if (act == 0) {
            add_indicator(b, it.point, 0, alpha);
        } else if (act == 3 && math::distance(p[0], p[1]) < kIndicatorMerge) {
            add_indicator(b, p[0], 3, alpha);
        } else {
            for (int h = 0; h < kHands; h++) {
                if (act & (1u << h)) add_indicator(b, p[h], (uint8_t)(1u << h), alpha);
            }
        }
    }
    // The held objects' aim dots, fading along the line.
    for (int h = 0; h < kHands; h++) {
        const Aim &a = g_result.hand[h].aim;
        if (!a.on) continue;
        Vec3 pts[kAimDots];
        const int n = aim_points(a, pts);
        for (int i = 0; i < n; i++)
            add_indicator(b, pts[i], (uint8_t)(1u << h), 1.0f - 0.6f * (float)i / (float)kAimDots, IndicatorKind::kAimDot);
    }
    const uint32_t s = g_ind_seq.load(std::memory_order_relaxed);
    g_ind_seq.store(s + 1, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_release);
    memcpy(&g_ind, &b, offsetof(Indicators, ring) + sizeof(Indicator) * (size_t)b.count);
    g_ind_seq.store(s + 2, std::memory_order_release);
}

void log_window(const Window &s)
{
    if (s.active_frames == 0) return;
    char prompts[160] = "";
    size_t len = 0;
    for (int p = 0; p < g_n_providers; p++) {
        for (int k = 0; k < kMaxKinds; k++) {
            if (s.prompt_frames[p][k] == 0 || len + 4 >= sizeof prompts) continue;
            const int m = snprintf(prompts + len, sizeof prompts - len, " %s=%u", kind_name(g_providers[p], (uint16_t)k),
                                   s.prompt_frames[p][k]);
            if (m > 0) len += (size_t)m < sizeof prompts - len ? (size_t)m : sizeof prompts - len - 1;
        }
    }
    MC2VR_LOG("interaction: frames=%u suspended R/L=%u/%u | disabled by the game: grab=%u fire=%u frames | grip "
              "presses R/L=%u/%u releases=%u/%u activations=%u/%u ignored (suspended)=%u/%u (grab disabled)=%u/%u | "
              "nothing in reach=%u (nearest beyond reach %.2f m %s) | fire held awaiting a fresh press R/L=%u/%u "
              "(fire disabled)=%u/%u | prompt frames:%s",
              s.active_frames, s.suspended_frames[kRight], s.suspended_frames[kLeft], s.grab_disabled_frames,
              s.fire_disabled_frames, s.presses[kRight], s.presses[kLeft], s.releases[kRight], s.releases[kLeft],
              s.activations[kRight], s.activations[kLeft], s.ignored[kRight], s.ignored[kLeft],
              s.gated_presses[kRight], s.gated_presses[kLeft], s.nothing, s.nearest_miss,
              s.nearest_kind != nullptr ? s.nearest_kind : "-", s.fire_held_unarmed[kRight],
              s.fire_held_unarmed[kLeft], s.fire_held_disabled[kRight], s.fire_held_disabled[kLeft],
              len ? prompts : " none");
    for (int b = 0; b < kButtons; b++) {
        if (s.claim_frames[b] == 0 && s.button_stock[b] == 0) continue;
        MC2VR_LOG("interaction: %s claimed frames=%u | presses taken=%u, the game's=%u, not taken (disabled)=%u | aim "
                  "indicator frames R/L=%u/%u",
                  button_name(static_cast<Button>(b)), s.claim_frames[b], s.button_claimed[b], s.button_stock[b],
                  s.button_gated[b], s.aim_frames[kRight], s.aim_frames[kLeft]);
    }
}

// The hold fire was last delivered for, when its provider no longer takes
// part (the hands stopped following the controllers, or the situation is
// one it doesn't serve): a fire that was down gets its release edge there,
// and the hand's fire starts afresh (disarmed).
void release_unserved(const Frame &f, int h)
{
    HandState &st = g_hand[h];
    if (st.hold.empty() || served(st.hold.provider)) return;
    if (st.fire) {
        MC2VR_LOG("interaction: %s fire released (%s) | frame %llu", hand_name(h),
                  !f.active ? "the hands stopped following the controllers"
                            : "its provider doesn't serve the situation",
                  (unsigned long long)f.number);
        const HandInput in{{false, false, true}, f.hand[h].fire};
        st.hold.provider->hold_update(g_off, h, st.hold, in);
    }
    st.fire = false;
    st.armed = false;
    st.hold = Hold{};
}

// An inactive step (no provider takes part): the hands start afresh, the
// providers' pass and end_frame run, the result is empty.
void step_inactive(const Frame &f)
{
    for (HandState &st : g_hand) st = HandState{};
    for (int b = 0; b < kButtons; b++) {
        for (int h = 0; h < kHands; h++) {
            g_button[b][h] = ButtonCore{f.button[b][h], false};
            g_result.button[b][h] = Result::ButtonState{};
            g_result.button[b][h].down = f.button[b][h];
        }
    }
    g_was_active = false;
    gather(f);
    for (int i = 0; i < g_n_providers; i++) g_providers[i]->end_frame(g_off);
    g_result.count = 0;
    for (Result::Hand &rh : g_result.hand) rh = Result::Hand{};
    g_result.prompt = Prompt{};
    g_result.prompt_hand = -1;
    publish_indicators();
}

}  // namespace

bool indicators(Indicators *out)
{
    for (int attempt = 0; attempt < 4; attempt++) {
        const uint32_t s0 = g_ind_seq.load(std::memory_order_acquire);
        if (s0 == 0 || (s0 & 1u) != 0) continue;
        memcpy(out, &g_ind, offsetof(Indicators, ring));
        int n = out->count;
        if (n < 0) n = 0;
        if (n > kMaxIndicators) n = kMaxIndicators;
        memcpy(out->ring, g_ind.ring, sizeof(Indicator) * (size_t)n);
        std::atomic_thread_fence(std::memory_order_acquire);
        if (g_ind_seq.load(std::memory_order_relaxed) == s0) {
            out->count = n;
            return true;
        }
    }
    return false;
}

void step(const Frame &in, Provider *const *providers, int n)
{
    if (n > kMaxProviders) {
        overflow_once(g_over_providers, "providers", "more than kMaxProviders");
        n = kMaxProviders;
    }
    g_providers = providers;
    g_n_providers = n;
    {
        Window s;
        if (g_window.take(&s)) log_window(s);
    }
    g_off = in;
    g_off.active = false;
    g_served = 0;
    for (int i = 0; i < n; i++) {
        if (in.active && providers[i]->serves(in.situation)) g_served |= 1u << i;
    }
    g_result.frame = in.number;
    g_result.active = g_served != 0;
    g_result.character = in.character;
    g_result.situation = in.situation;
    g_result.enabled = in.enabled;
    for (int h = 0; h < kHands; h++) release_unserved(in, h);
    if (g_served == 0) {
        step_inactive(in);
        return;
    }
    w.active_frames++;
    if (!(in.enabled & kActionGrab)) w.grab_disabled_frames++;
    if (!(in.enabled & kActionFire)) w.fire_disabled_frames++;
    const Frame &f = in;

    // The providers' pass. On the first active frame the hands start from
    // the current input: a grip still squeezed isn't a press, a trigger
    // still held waits for a fresh press.
    gather(f);
    if (!g_was_active) {
        g_was_active = true;
        for (int h = 0; h < kHands; h++) {
            HandState &st = g_hand[h];
            st = HandState{};
            st.grab = f.hand[h].grab > kGrabOpen;
            st.hold = g_result.hand[h].held;
        }
    }
    for (int h = 0; h < kHands; h++) {
        if (g_result.hand[h].suspended.on()) w.suspended_frames[h]++;
    }

    // Grips, right then left; after a change the next hand sees the new state.
    for (int h = kHands - 1; h >= 0; h--) {
        if (grip(f, h)) gather(f);
    }

    // Fire: each hand's input, for what it holds.
    bool changed = false;
    for (int h = kHands - 1; h >= 0; h--) {
        g_result.hand[h].grab = g_hand[h].grab;
        changed |= fire(f, h);
    }
    if (changed) gather(f);
    if (buttons(f)) gather(f);
    for (int h = 0; h < kHands; h++) {
        if (g_result.hand[h].aim.on) w.aim_frames[h]++;
    }
    for (int i = 0; i < n; i++) providers[i]->end_frame(frame_for(f, i));

    // The prompts.
    for (int h = 0; h < kHands; h++) {
        Result::Hand &rh = g_result.hand[h];
        Prompt p;
        if (!grab_blocked(f, h)) {
            if (!rh.held.empty()) {
                p = rh.release.none() ? rh.label : rh.release;
            } else if (rh.candidate >= 0 && g_result.items[rh.candidate].prompt) {
                const Interactable &it = g_result.items[rh.candidate];
                p = {it.provider, it.kind, it.id};
            }
        }
        rh.prompt = p;
        HandState &st = g_hand[h];
        if (!(p == st.prompt)) {
            st.prompt = p;
            st.since = f.number;
        }
    }
    const HandState &r = g_hand[kRight], &l = g_hand[kLeft];
    const bool left = !l.prompt.none() && (r.prompt.none() || l.since > r.since);
    g_result.prompt = left ? l.prompt : r.prompt;
    g_result.prompt_hand = g_result.prompt.none() ? -1 : left ? kLeft : kRight;
    if (!g_result.prompt.none()) {
        const int pi = provider_index(g_result.prompt.provider);
        if (g_result.prompt.kind >= kMaxKinds) overflow_once(g_over_kinds, "prompt kinds", "kind >= kMaxKinds (stats)");
        else if (pi >= 0) w.prompt_frames[pi][g_result.prompt.kind]++;
    }
    publish_indicators();
}

const Result &result() { return g_result; }

bool button_taken(Button b, int hand, uint64_t frame)
{
    const int i = static_cast<int>(b);
    if (i < 0 || i >= kButtons || hand < 0 || hand >= kHands) return false;
    const Result::ButtonState &bs = g_result.button[i][hand];
    if (g_result.frame == frame) return bs.taken;
    // Ahead of this frame's step: its decision will follow the last claim.
    return bs.taken || (g_result.active && bs.claimed && (g_result.enabled & kButtonAction[i]));
}

void report_window() { g_window.request(); }

} // namespace mc2vr::interaction
