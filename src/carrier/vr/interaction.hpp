// VR interactions (docs/interaction.md): what the tracked hands can grab,
// hold, use and let go of, for every kind of VR-native interaction (weapons
// today; later steering wheels, grenades, the in-world PDA, emplaced guns).
//
// Providers own the things: one pass a frame (Provider::update) publishes
// their interactables (a grab point, a per-hand activation test, a priority),
// what each hand holds of theirs with its release preview, and the hands they
// suspend; the engine calls behind each decision stay in the provider. The
// core owns the hands: the input edges (grab with hysteresis, fire), the hold
// state machine, the choice of each empty hand's candidate (priority, then
// distance), the prompt across both hands, and one per-frame result that the
// prompt, the logs and the grab indicators (vr/grab_rings) all read.
//
// Layering: the core (interaction.cpp) is engine-agnostic VR logic: it knows
// no game types or calls. Its game side (interaction_game.{hpp,cpp}) builds
// each frame's input from tracking and the tracked character, calls step,
// and hands the prompt to the game's context-action prompt; the provider
// list is there.
#pragma once

#include <cstddef>
#include <cstdint>

#include "vr/tracking.hpp"
#include "vr/vec_math.hpp"

namespace mc2vr::interaction {

inline constexpr int kHands = 2;  // tracking's indices: 0 left, 1 right
inline constexpr int kLeft = 0, kRight = 1;
inline constexpr uint8_t kBothHands = 0x3;  // a hand mask: bit h = hand h
inline const char *hand_name(int hand) { return hand == kLeft ? "left" : "right"; }

// Grab hysteresis on the grab action's analog value.
inline constexpr float kGrabClose = 0.6f;    // the grab action closes the hand above this
inline constexpr float kGrabOpen = 0.35f;    // and opens it below this
// Grab points within this distance of an unsuspended hand are listed for the
// grab indicators (Result::in_range).
inline constexpr float kIndicatorRange = 2.0f;      // full opacity within this (m)
inline constexpr float kIndicatorFadeRange = 3.0f;  // fading in from here to kIndicatorRange (m)

class Provider;

// One frame's input (the game side builds it).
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
        bool fire_down = false;  // the fire action held (the game side's threshold)
    } hand[kHands];

    bool grip_ok(int h) const { return stage && (hand[h].grip.flags & tracking::kValid) == tracking::kValid; }
};

// What a hand holds: a provider's object (provider null = empty).
struct Hold {
    Provider *provider = nullptr;
    uint16_t kind = 0;  // the provider's kind (0 is reserved: none)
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

// Why a hand is suspended: what it can't do then is the same for every reason
// (no grabs, no candidate, no prompt, fire reads as released; a release still
// goes to the holder); the reason lets readers tell them apart.
enum class Suspension : uint8_t {
    kNone,
    kScene,      // a scene / cinematic: the hands were emptied for it
    kStockItem,  // the hand holds an item the game's own controls drive (the airstrike designator)
    kOther,
};
struct Suspend {
    Suspension why = Suspension::kNone;
    const char *text = nullptr;  // for logs
    bool on() const { return why != Suspension::kNone; }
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
    float palm_dist = -1.0f;     // the nearest unsuspended tracked palm to point (m; < 0 = not measured)
    bool active[kHands] = {};    // the hand's candidate: what its grab would activate now
};

// An input edge of one hand this frame.
struct Edge {
    bool down, pressed, released;
};
// A holding hand's input for what it holds (Provider::hold_update). Fire is
// masked while the hand is suspended, and after the hand's hold changed it
// stays up until the trigger opens and is pressed again.
struct HandInput {
    Edge fire;
    float fire_value;  // the fire action, 0..1 (unmasked)
};

// A provider's one state pass (Provider::update) publishes into this.
class Publisher {
public:
    // Something an empty hand can grab.
    virtual void add(const Interactable &item) = 0;
    // Hand h holds the provider's (kind, id); prompt_kind != 0: releasing it
    // now would do (prompt_kind, prompt_target) (the release preview).
    virtual void hold(int hand, uint16_t kind, uint32_t id, uint16_t prompt_kind = 0, uint32_t prompt_target = 0) = 0;
    // The hands in the mask can't interact now. Several reasons for one hand:
    // the first provider's wins.
    virtual void suspend(uint8_t hands, Suspension why, const char *text) = 0;
protected:
    ~Publisher() = default;
};

// What Provider::describe names.
enum class Text : uint8_t {
    kKind,    // a kind's name, for logs ("grab", "draw", "gun"); id unused
    kPrompt,  // a prompt's display text: (kind, target = id)
    kHand,    // extra context on a hand for the grip edge log (id = the hand), e.g. its slot zone
};

// A provider: one family of interactable things. Update thread. Each step:
//   - update(frame, out), every frame (also inactive ones, frame.active
//     false: the core takes nothing from it then): the provider's one state
//     pass. The core runs it again after a hand changed something (activate,
//     release, or a hold_update returning true), so the other hand sees the
//     new state in the same frame; nothing else asks the provider for state.
//   - activate / release: a hand's grab edge (right hand first);
//   - hold_update: each holding hand's input, every active frame;
//   - end_frame: after the hands, every frame.
// The provider's state is the truth for holds (the engine may put things
// into or out of a hand: loads, scenes, scripts).
class Provider {
public:
    explicit Provider(const char *name) : name_(name) {}
    const char *name() const { return name_; }

    virtual void update(const Frame &, Publisher &) = 0;
    // The empty hand's grab activated item (its candidate): take it.
    virtual void activate(const Frame &, int hand, const Interactable &item) = 0;
    // The hand let go of what it holds; ends everything the hold was doing
    // (a held trigger included).
    virtual void release(const Frame &, int hand, const Hold &hold) = 0;
    // The hand's input for what it holds (a gun fires, a grenade is thrown
    // through the game). True if it changed what a hand holds.
    virtual bool hold_update(const Frame &, int, const Hold &, const HandInput &) { return false; }
    virtual void end_frame(const Frame &) {}
    // Text for logs and prompts (see Text): a static string or buf; nullptr =
    // none.
    virtual const char *describe(Text what, uint16_t kind, uint32_t id, char *buf, size_t n) const = 0;
protected:
    ~Provider() = default;
private:
    const char *name_;
};

inline constexpr int kMaxItems = 48;

// The per-frame interaction result (update thread; valid after step).
struct Result {
    uint64_t frame = 0;
    bool active = false;
    uint32_t character = 0;
    struct Hand {
        bool grab = false;      // the grab action held (hysteresis)
        bool fire = false;      // the fire action as the hold sees it (masked, see HandInput)
        Suspend suspended;      // the hand's suspension
        Hold held;
        Prompt release;         // the held object's release preview (none while suspended)
        int candidate = -1;     // items[] index: what a grab would activate (empty hand), -1 = none
        Prompt prompt;          // the hand's prompt (candidate's, or the held object's release)
    } hand[kHands];
    Prompt prompt;              // the one shown: the hand whose prompt appeared last
    int prompt_hand = -1;
    int count = 0;
    Interactable items[kMaxItems];

    // An item for the grab indicators: a ring, within kIndicatorFadeRange of
    // an unsuspended hand.
    static bool in_range(const Interactable &it)
    {
        return it.indicator && it.has_point && it.palm_dist >= 0.0f && it.palm_dist <= kIndicatorFadeRange;
    }
};

// The core's frame: providers, then the hands (see Provider). providers[0, n)
// in priority order of their holds, suspensions and logs.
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
// the end of every step (empty on inactive frames). False if no consistent
// copy could be taken (the writer kept it busy) or none exists yet.
bool indicators(Indicators *out);

// 10 s window report (poller: asks; the next step logs it).
void report_window();

} // namespace mc2vr::interaction
