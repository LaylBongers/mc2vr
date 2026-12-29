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
// distance), the prompt across both hands, the claimable buttons (a
// hand-agnostic command with a stock meaning, e.g. "use", that a provider
// takes over while its claim stands), and one per-frame result that the
// prompt, the logs, the stock input (vr/controls) and the indicators
// (vr/grab_rings: rings, aim dots) all read.
//
// Layering: the core (interaction.cpp) is engine-agnostic VR logic: it knows
// no game types or calls. Its game side (interaction_game.{hpp,cpp}) runs the
// step as a player-level stage of the game's player update: it builds each
// frame's input from tracking, the tracked character and the engine's say
// over the player (the situation, the per-action enables), calls step, and
// hands the prompt to the game's context-action prompt; the provider list is
// there.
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

// The actions the game can disable (Frame::enabled bits). The game side maps
// each to the engine's own input gate.
inline constexpr uint8_t kActionGrab = 1u << 0;  // grab presses activate (a release always reaches the holder)
inline constexpr uint8_t kActionFire = 1u << 1;  // fire reaches the held object (disabled: reads as released)
inline constexpr uint8_t kActionSupport = 1u << 3;  // the support menu's opener (D-pad up) reaches the controls: the support slot takes part
inline constexpr uint8_t kActionUse = 1u << 2;   // the use button can be claimed (kButtonAction; disabled: no claim takes a press)

// The claimable buttons: per-hand buttons that have a stock meaning (the
// game side answers the game's queries with them) and that a provider can
// take over on one hand while a claim of its for that hand stands
// (Publisher::claim). A press of hand h's button is taken by the
// highest-priority claim for (button, h) at the press, through to its
// release; without one it's the stock command's.
enum class Button : uint8_t {
    kUse,  // each hand's primary face button: the game's context action ("use"; vr/controls)
};
inline constexpr int kButtons = 1;
inline const char *button_name(Button b) { return b == Button::kUse ? "use" : "?"; }
// Each button's gate (a kAction* bit of Frame::enabled): while the game
// disables it, no claim takes a press and no claim prompt shows (the stock
// command is the game's to refuse).
inline constexpr uint8_t kButtonAction[kButtons] = {kActionUse};
// One frame's input (the game side builds it).
struct Frame {
    uint64_t number = 0;       // the game's frame count (logs)
    bool active = false;       // the hands follow the controllers (the tracked character)
    uint32_t character = 0;    // the tracked character (the VR player's human), 0 when inactive
    // The game's say over the hands, opaque here: the player's situation (the
    // game side's ids; each provider serves some, Provider::serves) and the
    // actions it enables this frame (kAction*; a disabled action is gated
    // like a suspension, for both hands).
    uint32_t situation = 0;
    uint8_t enabled = 0;
    const char *gating = nullptr;  // why actions are disabled (logs), nullptr = none
    bool stage = false;        // head and grip poses below are this or the previous update's
    tracking::Pose head;       // STAGE: the HMD the body was last posed from
    math::Quat stage_to_world; // a STAGE direction -> the game world (valid with stage)
    bool button[kButtons][kHands] = {};  // the claimable buttons held, per hand (Button)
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

// Why a provider suspends a hand (VR-only policy the engine's input gate has
// no form for; the engine's own gate is Frame::enabled): what it can't do
// then is the same for every reason (no grabs, no candidate, no prompt, fire
// reads as released; a release still goes to the holder); the reason lets
// readers tell them apart.
enum class Suspension : uint8_t {
    kNone,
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

// A claim on one hand's button (Publisher::claim): while it stands, a press
// of that hand's button is the claimer's (Provider::press) instead of the
// stock command's. The other hand's button stays the stock command's.
struct Claim {
    Button button = Button::kUse;
    int hand = -1;              // the hand whose button (a claim without a hand is dropped; so is a suspended hand's)
    int priority = 0;           // the highest wins; equal: publish order
    uint16_t kind = 0;          // the provider's names for it (logs, Provider::press)
    uint32_t id = 0;
    Provider *provider = nullptr;  // core-filled
};

// Where a hand's held object would go if released by its use now (a throw):
// the aim indicator (vr/grab_rings draws dots along it) and, later, a
// trajectory preview. Game world.
struct Aim {
    bool on = false;
    math::Vec3 origin;    // the release point
    math::Vec3 velocity;  // m/s at release (direction · speed)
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
    // Hand h's held object (this provider's, published by hold) is
    // (label_kind, label_target): what it is, shown while there's no release
    // preview (no other display yet: the in-world GUI will carry it).
    virtual void label(int hand, uint16_t label_kind, uint32_t label_target) = 0;
    // The hands in the mask can't interact now. Several reasons for one hand:
    // the first provider's wins.
    virtual void suspend(uint8_t hands, Suspension why, const char *text) = 0;
    // A claim on a button for this frame (Claim).
    virtual void claim(const Claim &c) = 0;
    // Hand h's held object would be released along this (Aim): the aim
    // indicator. The first provider's wins.
    virtual void aim(int hand, const Aim &a) = 0;
protected:
    ~Publisher() = default;
};

// What Provider::describe names.
enum class Text : uint8_t {
    kKind,    // a kind's name, for logs ("grab", "draw", "gun"); id unused
    kPrompt,  // a prompt's display text: (kind, target = id)
    kHand,    // extra context on a hand for the grip edge log (id = the hand), e.g. its slot zone
};

// A provider: one family of interactable things, serving some situations
// (serves). Update thread. Each step:
//   - update(frame, out), every frame (also inactive ones, frame.active
//     false: the hands don't follow the controllers, or the provider doesn't
//     serve the situation; the core takes nothing from it then): the provider's one state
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

    // Whether the provider's things are in play in the situation (Frame::situation).
    virtual bool serves(uint32_t situation) const = 0;
    virtual void update(const Frame &, Publisher &) = 0;
    // The empty hand's grab activated item (its candidate): take it.
    virtual void activate(const Frame &, int hand, const Interactable &item) = 0;
    // The hand let go of what it holds; ends everything the hold was doing
    // (a held trigger included).
    virtual void release(const Frame &, int hand, const Hold &hold) = 0;
    // The hand's input for what it holds (a gun fires, a grenade is thrown
    // through the game). True if it changed what a hand holds.
    virtual bool hold_update(const Frame &, int, const Hold &, const HandInput &) { return false; }
    // A press of a button its claim won (the claim as published this
    // frame). True if it changed what a hand holds.
    virtual bool press(const Frame &, const Claim &) { return false; }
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
    bool active = false;        // the hands follow the controllers and a provider serves the situation
    uint32_t character = 0;
    uint32_t situation = 0;     // the frame's (Frame::situation, enabled)
    uint8_t enabled = 0;
    struct Hand {
        bool grab = false;      // the grab action held (hysteresis)
        bool fire = false;      // the fire action as the hold sees it (masked, see HandInput)
        Suspend suspended;      // the hand's suspension
        Hold held;
        Prompt release;         // the held object's release preview (none while suspended or grab is disabled)
        Prompt label;           // the held object's label (Publisher::label)
        int candidate = -1;     // items[] index: what a grab would activate (empty hand), -1 = none
        Prompt prompt;          // the hand's prompt (candidate's, or the held object's release, else its label)
        Aim aim;                // the held object's release (the aim indicator); off while suspended
    } hand[kHands];
    struct ButtonState {
        bool down = false;      // the hand's button held (Frame::button)
        bool claimed = false;   // a claim for this hand stands this frame (claim below)
        Claim claim;            // the winning claim (claimed)
        bool taken = false;     // the current press (press to release, both frames included) is a claimer's
    } button[kButtons][kHands];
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
// in priority order of their holds, suspensions and logs. A provider takes
// part only while in.active and it serves in.situation; when it stops, a fire
// it had down gets its release edge.
void step(const Frame &in, Provider *const *providers, int n);
const Result &result();

// ---- grab indicators (vr/grab_rings draws them) ----
// One ring: an in-range item (Result::in_range) that no hand holds, at its
// point; a hand's candidate at the point that hand would grab instead (one
// ring per highlighting hand, merged when both grab the same spot).
enum class IndicatorKind : uint8_t {
    kRing,    // a grab point
    kAimDot,  // a dot of a held object's release line (Aim)
};
struct Indicator {
    math::Vec3 point;   // game world
    uint8_t hands = 0;  // bit h: hand h's grab would activate it (the highlight); 0 = in range only. Aim dots: the hand's bit
    float alpha = 1.0f; // 1 within kIndicatorRange, fading to 0 at kIndicatorFadeRange
    IndicatorKind kind = IndicatorKind::kRing;
};
// The aim indicator: dots along the release direction from the release
// point (a straight line; a trajectory preview would lay them along the arc
// instead, from the same Aim).
inline constexpr int kAimDots = 8;
inline constexpr float kAimDotSpacing = 0.3f;  // m
inline constexpr int kMaxIndicators = kMaxItems + kHands + kHands * kAimDots;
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

// The stock input's view of one hand's claimable button (vr/controls, update
// thread): whether its current press belongs to a claimer, so the game's queries
// don't see it (press, held and release). frame = the game's frame count:
// before this frame's step the last step's claim stands in for the step's
// decision (readers ahead of the player update).
bool button_taken(Button b, int hand, uint64_t frame);

// 10 s window report (poller: asks; the next step logs it).
void report_window();

} // namespace mc2vr::interaction
