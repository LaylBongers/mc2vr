// VR interactions, the core — see interaction.hpp. Engine-agnostic: no game
// types or calls here (the game side is interaction_game.cpp).

#include "vr/interaction.hpp"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstring>

#include "log.hpp"

namespace mc2vr::interaction {

namespace {

using math::Vec3;

constexpr int kMaxProviders = 4;
constexpr int kMaxKinds = 8;

// The hands' own state, across frames.
struct HandState {
    bool grab;            // the grab action held (hysteresis)
    bool fire;            // the fire action held last frame (masked while suspended)
    Prompt prompt;        // its prompt and the frame it appeared (the newest one is shown)
    uint64_t since;
};
HandState g_hand[kHands] = {};

Result g_result{};
Provider *const *g_providers = nullptr;
int g_n_providers = 0;

// Window stats (update thread).
struct Window {
    uint32_t presses[kHands], releases[kHands], ignored, nothing;
    float nearest_miss;  // closest grab point beyond reach at a press that activated nothing (m), 0 = none
    const char *nearest_kind;
    uint32_t activations[kHands];
    uint32_t prompt_frames[kMaxProviders][kMaxKinds];
    uint32_t active_frames, suspended_frames;
};
Window w{};

int provider_index(const Provider *p)
{
    for (int i = 0; i < g_n_providers && i < kMaxProviders; i++) {
        if (g_providers[i] == p) return i;
    }
    return -1;
}

class Collector final : public Publisher {
public:
    Provider *provider = nullptr;
    const Frame *frame = nullptr;
    void add(const Interactable &item) override
    {
        if (g_result.count >= kMaxItems) return;
        Interactable &it = g_result.items[g_result.count++];
        it = item;
        it.provider = provider;
        it.palm_dist = -1.0f;
        for (int h = 0; h < kHands; h++) {
            it.active[h] = false;
            if (!it.has_point || !frame->hand[h].palm_ok) continue;
            const float d = math::distance(it.point, frame->hand[h].palm);
            if (it.palm_dist < 0.0f || d < it.palm_dist) it.palm_dist = d;
        }
    }
};

// What hand h holds: the first provider claiming it.
Hold claim(const Frame &f, int h)
{
    Hold hold;
    for (int i = 0; i < g_n_providers; i++) {
        if (g_providers[i]->held(f, h, &hold)) {
            hold.provider = g_providers[i];
            return hold;
        }
    }
    return Hold{};
}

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

// Publishes every provider's interactables and settles the hands' holds and
// candidates. Suspended: nothing is offered.
void gather(const Frame &f)
{
    g_result.count = 0;
    if (f.suspended == nullptr) {
        Collector c;
        c.frame = &f;
        for (int i = 0; i < g_n_providers; i++) {
            c.provider = g_providers[i];
            g_providers[i]->publish(f, c);
        }
    }
    for (int h = 0; h < kHands; h++) {
        Result::Hand &rh = g_result.hand[h];
        rh.held = claim(f, h);
        rh.candidate = rh.held.empty() && f.suspended == nullptr ? choose(h) : -1;
        if (rh.candidate >= 0) g_result.items[rh.candidate].active[h] = true;
    }
}

const char *hold_text(const Hold &hold, char *buf, size_t n)
{
    if (hold.empty()) return "empty";
    snprintf(buf, n, "holding %s %08X", hold.provider->kind_name(hold.kind), hold.id);
    return buf;
}

// The providers' notes on the hand (e.g. its slot zone), " | "-separated.
void hand_notes(const Frame &f, int h, char *out, size_t n)
{
    size_t len = 0;
    out[0] = 0;
    for (int i = 0; i < g_n_providers && len + 4 < n; i++) {
        char note[192];
        g_providers[i]->hand_note(f, h, note, sizeof note);
        if (note[0] == 0) continue;
        const int k = snprintf(out + len, n - len, " | %s", note);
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
            w.nearest_kind = it.provider->kind_name(it.kind);
        }
    }
    size_t len = 0;
    out[0] = 0;
    for (int k = 0; k < kinds && len + 4 < n; k++) {
        const Interactable &it = *nearest[k].it;
        const int m = snprintf(out + len, n - len, "%s%s %08X %.2f m (reach %.2f)", k ? ", " : "",
                               it.provider->kind_name(it.kind), it.id, it.hand[h].dist, it.reach);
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
    hand_notes(f, h, notes, sizeof notes);
    if (!st.grab) {
        w.releases[h]++;
        MC2VR_LOG("interaction: %s grip release (%s)%s | frame %llu", hand_name(h), held, notes,
                  (unsigned long long)f.number);
        if (rh.held.empty()) return false;
        const Hold hold = rh.held;
        hold.provider->release(f, h, hold);
        return true;
    }
    if (f.suspended != nullptr) {
        // Suspended (a scene started with the hands emptied): they stay empty.
        w.ignored++;
        MC2VR_LOG("interaction: %s grip press ignored: %s | frame %llu", hand_name(h), f.suspended,
                  (unsigned long long)f.number);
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
              item.provider->kind_name(item.kind), item.id, item.priority, item.hand[h].dist, notes,
              (unsigned long long)f.number);
    item.provider->activate(f, h, item);
    return true;
}

// ---- grab indicators ----
// Single writer (the update thread, end of step), any reader: a seqlock.
std::atomic<uint32_t> g_ind_seq{0};
Indicators g_ind;     // guarded by g_ind_seq
Indicators g_ind_build;  // the writer's scratch

// Merge distance for two hands highlighting the same item at one spot.
constexpr float kIndicatorMerge = 0.01f;

void add_indicator(Indicators &out, const Vec3 &p, uint8_t hands, float alpha)
{
    if (out.count >= kMaxIndicators) return;
    out.ring[out.count].point = p;
    out.ring[out.count].hands = hands;
    out.ring[out.count].alpha = alpha;
    out.count++;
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
    const uint32_t s = g_ind_seq.load(std::memory_order_relaxed);
    g_ind_seq.store(s + 1, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_release);
    memcpy(&g_ind, &b, offsetof(Indicators, ring) + sizeof(Indicator) * (size_t)b.count);
    g_ind_seq.store(s + 2, std::memory_order_release);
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
    g_providers = providers;
    g_n_providers = n;
    g_result.frame = in.number;
    g_result.active = in.active;
    g_result.character = in.character;
    g_result.suspended = nullptr;
    for (int i = 0; i < n; i++) providers[i]->begin_frame(in);
    if (!in.active) {
        // Re-armed when the hands follow the controllers again (nothing is
        // released: the provider's state stays the truth).
        for (HandState &st : g_hand) {
            st.grab = false;
            st.prompt = Prompt{};
        }
        g_result.count = 0;
        for (Result::Hand &rh : g_result.hand) rh = Result::Hand{};
        g_result.prompt = Prompt{};
        g_result.prompt_hand = -1;
        publish_indicators();
        return;
    }
    w.active_frames++;
    Frame f = in;
    for (int i = 0; i < n && f.suspended == nullptr; i++) f.suspended = providers[i]->suspended(f);
    g_result.suspended = f.suspended;
    if (f.suspended != nullptr) w.suspended_frames++;

    // Grips, right then left; after a change the next hand sees the new state.
    gather(f);
    for (int h = kHands - 1; h >= 0; h--) {
        if (grip(f, h)) gather(f);
    }

    // Fire: each hand's action, for what it holds.
    for (int h = kHands - 1; h >= 0; h--) {
        HandState &st = g_hand[h];
        const bool down = f.suspended == nullptr && f.hand[h].fire > kFireDown;
        const Fire fire{down, down && !st.fire, !down && st.fire};
        st.fire = down;
        g_result.hand[h].grab = st.grab;
        g_result.hand[h].fire = down;
        const Hold hold = claim(f, h);
        if (!hold.empty()) hold.provider->use(f, h, hold, fire);
    }
    for (int i = 0; i < n; i++) providers[i]->end_frame(f);

    // The result: final holds, candidates, prompts.
    gather(f);
    for (int h = 0; h < kHands; h++) {
        Result::Hand &rh = g_result.hand[h];
        Prompt p;
        if (f.suspended == nullptr) {
            if (!rh.held.empty()) {
                if (rh.held.provider->release_prompt(f, h, rh.held, &p)) p.provider = rh.held.provider;
                else p = Prompt{};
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
        char text[8];
        const int pi = provider_index(g_result.prompt.provider);
        if (pi >= 0 && g_result.prompt.kind < kMaxKinds &&
            g_result.prompt.provider->prompt_text(g_result.prompt.kind, g_result.prompt.target, text, sizeof text))
            w.prompt_frames[pi][g_result.prompt.kind]++;
    }
    publish_indicators();
}

const Result &result() { return g_result; }

void report_window()
{
    const Window s = w;
    w = Window{};
    if (s.active_frames == 0) return;
    char prompts[160] = "";
    size_t len = 0;
    for (int p = 0; p < g_n_providers && p < kMaxProviders; p++) {
        for (int k = 0; k < kMaxKinds; k++) {
            if (s.prompt_frames[p][k] == 0 || len + 4 >= sizeof prompts) continue;
            const int m = snprintf(prompts + len, sizeof prompts - len, " %s=%u", g_providers[p]->kind_name((uint16_t)k),
                                   s.prompt_frames[p][k]);
            if (m > 0) len += (size_t)m < sizeof prompts - len ? (size_t)m : sizeof prompts - len - 1;
        }
    }
    MC2VR_LOG("interaction: frames=%u suspended=%u | grip presses R/L=%u/%u releases=%u/%u activations=%u/%u ignored "
              "(suspended)=%u | nothing in reach=%u (nearest beyond reach %.2f m %s) | prompt frames:%s",
              s.active_frames, s.suspended_frames, s.presses[kRight], s.presses[kLeft], s.releases[kRight],
              s.releases[kLeft], s.activations[kRight], s.activations[kLeft], s.ignored, s.nothing, s.nearest_miss,
              s.nearest_kind != nullptr ? s.nearest_kind : "-", len ? prompts : " none");
}

} // namespace mc2vr::interaction
