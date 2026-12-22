// VR interactions (docs/interaction.md): what the tracked hands can grab,
// hold, use and let go of, for every kind of VR-native interaction (weapons
// today; later steering wheels, grenades, the in-world PDA, emplaced guns).
//
// Providers own the things: each frame they publish interactables (a grab
// point, a per-hand activation test, a priority) and answer for what a hand
// holds; the engine calls that make each decision stay in the provider. The
// core owns the hands: the input edges (grab with hysteresis, fire), the hold
// state machine, the choice of each empty hand's candidate (priority, then
// distance), the prompt across both hands, and one per-frame result that the
// prompt, the logs and the grab indicators (vr/grab_rings) all read.
//
// Layering: the core (interaction.cpp) is engine-agnostic VR logic: it knows
// no game types or calls. Its game side (interaction_game.cpp) builds each
// frame's input from tracking and the tracked character, calls step, and
// hands the prompt to the game's context-action prompt. The provider list is
// in interaction_game.cpp.
#pragma once

#include <cstddef>
#include <cstdint>

#include "vr/tracking.hpp"
#include "vr/vec_math.hpp"

namespace mc2vr::interaction {

inline constexpr int kHands = 2;  // tracking's indices: 0 left, 1 right
inline constexpr int kLeft = 0, kRight = 1;
inline const char *hand_name(int hand) { return hand == kLeft ? "left" : "right"; }

// Thresholds on the actions' analog values.
inline constexpr float kGrabClose = 0.6f;    // the grab action closes the hand above this
inline constexpr float kGrabOpen = 0.35f;    // and opens it below this (hysteresis)
inline constexpr float kFireDown = 128.5f / 255.0f;  // fire held: the pad layer's "held" threshold (byte > 0x80)
// Grab points within this distance of either hand are listed for the grab
// indicators (Result::in_range).
inline constexpr float kIndicatorRange = 2.0f;      // full opacity within this (m)
inline constexpr float kIndicatorFadeRange = 3.0f;  // fading in from here to kIndicatorRange (m)

class Provider;

// One frame's input (game side), plus the suspension the core adds.
struct Frame {
    uint64_t number = 0;       // the game's frame count (logs)
    bool active = false;       // the hands follow the controllers (the tracked character, on foot)
    uint32_t character = 0;    // the tracked character (the VR player's human), 0 when inactive
    bool stage = false;        // head and grip poses below are this or the previous update's
    tracking::Pose head;       // STAGE: the HMD the body was last posed from
    struct Hand {
        bool palm_ok = false;  // the character's palm (its hand hardpoint), game world
        math::Vec3 palm;
        tracking::Pose grip;   // STAGE controller grip pose (flags as located; valid only with stage)
        float grab = 0.0f;     // the grab action, 0..1
        float fire = 0.0f;     // the fire action, 0..1
    } hand[kHands];
    // Set by the core from the providers (Provider::suspended) before any
    // provider sees the frame's hands: no grabs, no candidates, no prompts,
    // fire reads as released; releases still happen. nullptr = not suspended.
    const char *suspended = nullptr;

    bool grip_ok(int h) const { return stage && (hand[h].grip.flags & tracking::kValid) == tracking::kValid; }
};

// What a hand holds: a provider's object (provider null = empty).
struct Hold {
    Provider *provider = nullptr;
    uint16_t kind = 0;  // the provider's kind
    uint32_t id = 0;    // the provider's object (a game handle for weapons)
    bool empty() const { return provider == nullptr; }
    bool operator==(const Hold &o) const { return provider == o.provider && kind == o.kind && id == o.id; }
};

// A prompt: what gripping (empty hand) or releasing (holding hand) would do,
// as text from its provider. provider null = none.
struct Prompt {
    Provider *provider = nullptr;
    uint16_t kind = 0;
    uint32_t target = 0;
    bool none() const { return provider == nullptr; }
    bool operator==(const Prompt &o) const { return provider == o.provider && kind == o.kind && target == o.target; }
};

// Something a hand can grab, published by its provider each frame.
struct Interactable {
    // Provider-filled.
    uint16_t kind = 0;
    uint32_t id = 0;
    int priority = 0;            // higher wins; equal: the nearer grab point
    bool has_point = false;      // a world grab point (indicators, the range test)
    math::Vec3 point;            // game world; the representative point when the grab point varies per hand
    bool indicator = false;      // gets a ring (vr/grab_rings); the shoulder slots don't, for now
    bool indicator_when_active = false;  // the ring only while a hand's grab would activate it (the support point)
    bool prompt = false;         // grabbing it shows a prompt (kind, id) through its provider
    float reach = 0.0f;          // the activation reach (logs; 0 = not a distance test)
    struct Test {
        bool ok = false;         // a grab of this (empty) hand activates it
        float dist = -1.0f;      // the hand to its grab point (m; < 0 = not measured)
        bool has_point = false;  // where this hand would grab (e.g. along a barrel), game world
        math::Vec3 point;
    } hand[kHands];
    // Core-filled.
    Provider *provider = nullptr;
    float palm_dist = -1.0f;     // the nearest tracked palm to point (m; < 0 = not measured)
    bool active[kHands] = {};    // the hand's candidate: what its grab would activate now
};

// The fire action of one hand this frame (suspension reads as released).
struct Fire {
    bool down, pressed, released;
};

// Collects a provider's interactables (Provider::publish).
class Publisher {
public:
    virtual void add(const Interactable &item) = 0;
protected:
    ~Publisher() = default;
};

// A provider: one family of interactable things. Update thread; called by
// step in this order each active frame:
//   begin_frame, suspended; grips (per hand, right then left: publish,
//   held, activate / release); held + fire per hand; end_frame; publish,
//   held, release_prompt (the result). Inactive frames: begin_frame only.
// publish and held may run more than once a frame (the core re-gathers after
// a hand changed something, so the next hand sees it).
class Provider {
public:
    virtual const char *name() const = 0;
    // A kind's name (logs: "grab", "draw", "stow"...).
    virtual const char *kind_name(uint16_t kind) const = 0;
    // Every frame, also inactive ones (frame.active false).
    virtual void begin_frame(const Frame &) {}
    // A reason the hands can't interact now (a scene, a stock-handled item),
    // nullptr = none. Suspends every provider.
    virtual const char *suspended(const Frame &) { return nullptr; }
    virtual void publish(const Frame &, Publisher &) = 0;
    // Hand h holds one of this provider's objects (the provider's state is
    // the truth: the engine may put things into or out of a hand).
    virtual bool held(const Frame &, int hand, Hold *out) = 0;
    // The empty hand's grab activated item (its candidate): take it.
    virtual void activate(const Frame &, int hand, const Interactable &item) = 0;
    // The hand let go of what it holds.
    virtual void release(const Frame &, int hand, const Hold &hold) = 0;
    // The hand's fire action, for what it holds (not suspended or not, every
    // active frame while it holds this provider's object).
    virtual void use(const Frame &, int, const Hold &, const Fire &) {}
    // After the grips and fire, every active frame.
    virtual void end_frame(const Frame &) {}
    // What releasing would do now (the holding hand's prompt); false = none.
    virtual bool release_prompt(const Frame &, int, const Hold &, Prompt *) { return false; }
    // A prompt's display text; false = no text.
    virtual bool prompt_text(uint16_t kind, uint32_t target, char *out, size_t n) const = 0;
    // Extra context for the core's grip edge log line (e.g. the hand's slot
    // zone); empty = none.
    virtual void hand_note(const Frame &, int, char *out, size_t n) const { if (n) out[0] = 0; }
protected:
    ~Provider() = default;
};

inline constexpr int kMaxItems = 48;

// The per-frame interaction result (update thread; valid after step).
struct Result {
    uint64_t frame = 0;
    bool active = false;
    uint32_t character = 0;
    const char *suspended = nullptr;
    struct Hand {
        bool grab = false;      // the grab action held (hysteresis)
        bool fire = false;      // the fire action held (masked while suspended)
        Hold held;
        int candidate = -1;     // items[] index: what a grab would activate (empty hand), -1 = none
        Prompt prompt;          // the hand's prompt (candidate's, or the held object's release)
    } hand[kHands];
    Prompt prompt;              // the one shown: the hand whose prompt appeared last
    int prompt_hand = -1;
    int count = 0;
    Interactable items[kMaxItems];

    // An item for the grab indicators: a ring, within kIndicatorRange of a hand.
    static bool in_range(const Interactable &it)
    {
        return it.indicator && it.has_point && it.palm_dist >= 0.0f && it.palm_dist <= kIndicatorFadeRange;
    }
};

// The core's frame: providers, then the hands (see Provider). providers[0, n)
// in priority order of their suspensions and logs.
void step(const Frame &in, Provider *const *providers, int n);
const Result &result();

// ---- grab indicators (vr/grab_rings draws them) ----
// One ring: an in-range item (Result::in_range) that no hand holds, at its
// point; a hand's candidate at the point that hand would grab instead (one
// ring per highlighting hand, merged when both grab the same spot).
struct Indicator {
    math::Vec3 point;   // game world
    uint8_t hands = 0;  // bit h: hand h's grab would activate it (the highlight); 0 = in range only
    float alpha = 1.0f; // 1 within kIndicatorRange, fading to 0 at kIndicatorFadeRange
};
inline constexpr int kMaxIndicators = kMaxItems + kHands;
// The set of one step, published at its end for the render thread.
struct Indicators {
    uint64_t frame = 0;       // the Result's frame
    int64_t published = 0;    // std::chrono::steady_clock ticks at publish (snapshot age)
    int count = 0;
    Indicator ring[kMaxIndicators];
};
// The latest published set, any thread: a seqlock the update thread writes at
// the end of every step (empty on inactive and suspended frames). False if no
// consistent copy could be taken (the writer kept it busy) or none exists yet.
bool indicators(Indicators *out);

// 10 s window report.
void report_window();

// ---- game side (interaction_game.cpp) ---------------------------------------------

// Update thread, before Player_FrameUpdate: builds the frame's input (the
// tracked character, its palms, the stage poses, the actions) and runs step
// over the provider list.
void on_before_player_update();

// Player_SetContextAction (reimplemented), update thread, for each player
// before its prompt is stored: for the tracked character with a prompt, puts
// it in place of the offer under id 18 (StowHVT, which the on-foot press
// ignores) and writes its text; true then. resend: the prompt changed while
// (id, target) may not have, so it must be sent again.
bool on_context_action(const uint8_t *player, int *id, uint32_t *target, char *text, size_t text_size, bool *resend);

} // namespace mc2vr::interaction
