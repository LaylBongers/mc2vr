// VR interactions, the game side — see interaction_game.hpp: the stage in the
// player update, each frame's input from tracking, the tracked character and
// the player's modes (situation, per-action enables), the provider list, and
// the prompt out through the game's context-action prompt.

#include "vr/belt.hpp"
#include "vr/steering_wheel.hpp"
#include "vr/steering_wheel_object.hpp"
#include "vr/gun_panels.hpp"
#include "vr/interaction_game.hpp"

#include <cstdint>
#include <cstdio>

#include "game/input.hpp"
#include "game/player.hpp"
#include "game/weapons.hpp"
#include "hooks/frame_tick.hpp"
#include "log.hpp"
#include "vr/controls.hpp"
#include "vr/full_body.hpp"
#include "vr/interaction.hpp"
#include "vr/tracking.hpp"
#include "vr/weapons.hpp"

namespace mc2vr::interaction {

namespace {

using namespace game;

// The palm hardpoints the hands' world positions come from (index = hand).
constexpr uint32_t kPalm[kHands] = {human_hardpoint::kLeftPalm, human_hardpoint::kRightPalm};

// Fire held: the pad layer's "held" threshold (byte > 0x80), as the stock
// controller would read the trigger.
constexpr float kFireDown = 128.5f / 255.0f;

// The providers, in the order the core asks them (holds, suspensions, logs).
Provider *const *providers(int *n)
{
    static Provider *const list[] = {
        &weapons::interaction_provider(),
        &belt::interaction_provider(),
        &steering_wheel::interaction_provider(),
    };
    *n = static_cast<int>(sizeof list / sizeof list[0]);
    return list;
}

Prompt g_sent;        // the prompt last sent to the HUD
Prompt g_sent_claim;  // and the claim's prompt beside it

uint32_t human_of(const uint8_t *player)
{
    return player != nullptr ? *reinterpret_cast<const uint32_t *>(player + player::kHuman) : 0;
}

template <typename T>
T field(const uint8_t *p, uintptr_t off)
{
    return *reinterpret_cast<const T *>(p + off);
}

// ---- the engine's say: situation and gating ----

// The modes by vtable, for the situation and the logs.
struct ModeName {
    uintptr_t vtbl;
    const char *name;
};
constexpr ModeName kModes[] = {
    {player_mode::kPdaVtbl, "pda"},           {player_mode::kPdaLikeVtbl, "pda-like"},
    {player_mode::kDebugVtbl, "debug"},       {player_mode::kPdaMenuVtbl, "pda menu"},
    {player_mode::kBinocularsVtbl, "binoculars"}, {player_mode::kNullVtbl, "null"},
    {player_mode::kScriptVtbl, "cinematic"},  {player_mode::kOnFootVtbl, "on foot"},
    {player_mode::kVehicleVtbl, "vehicle"},   {player_mode::kVehicleEnterVtbl, "vehicle enter"},
};
constexpr int kModeCount = static_cast<int>(sizeof kModes / sizeof kModes[0]);
constexpr uint32_t kUnknownMode = 1u << 31;  // a claimer bit: a mode not in kModes

int mode_index(uintptr_t vtbl)
{
    for (int i = 0; i < kModeCount; i++) {
        if (kModes[i].vtbl == vtbl) return i;
    }
    return -1;
}

uint32_t situation_of(uintptr_t vtbl)
{
    switch (vtbl) {
    case player_mode::kOnFootVtbl: return kSituationOnFoot;
    case player_mode::kVehicleEnterVtbl: return kSituationVehicleEnter;
    case player_mode::kVehicleVtbl: return kSituationVehicle;
    default: return kSituationNone;
    }
}

// The actions the engine gates, each by the logical pad id the gamepad's
// equivalent uses (docs/interaction_stage.md "Gating").
struct Gate {
    uint8_t action;
    int pad_id;
    const char *label;
};
constexpr Gate kGates[] = {
    {kActionGrab, pad_id::kRB, "grab (RB)"},
    {kActionFire, pad_id::kRT, "fire (RT)"},
    {kActionUse, pad_id::kY, "use (Y)"},
};
constexpr int kGateCount = static_cast<int>(sizeof kGates / sizeof kGates[0]);

// Why a gated id is disabled (bits).
enum Reason : uint8_t {
    kNoBaseMode = 1u << 0,    // no situation
    kInputOff = 1u << 1,      // player +0x244 = 0 (LuaPlayer_SetInputEnabled)
    kClaimedAbove = 1u << 2,  // an overlay claimed it (claimers)
    kNotClaimed = 1u << 3,    // the base mode's mask doesn't have it
    kInherited = 1u << 4,     // the base mode claims nothing: it sees the mask left by the modes above
    kPmc = 1u << 5,           // the on-foot PMC strip (player +0x463)
};
struct GateState {
    bool on;
    uint8_t why;        // Reason bits while off
    uint32_t claimers;  // kModes bits (kUnknownMode) of the overlays claiming the id
    bool operator==(const GateState &o) const { return on == o.on && why == o.why && claimers == o.claimers; }
};

// One read of the player's modes.
struct ModeRead {
    SituationDetail d;
    GateState gate[kGateCount];
};

// The base mode's view of the pad in the controls pass, as
// Player_UpdateModeControls and PlayerModeOnFoot_UpdateControls make it: per
// mode (list order) with a nonzero mask, enable = mask & ~(the union of the
// masks above, all low ids while +0x244 = 0); a mode claiming nothing
// inherits the binding's mask as left (here: as it stands, or as the last
// claiming mode above set it); on foot in the PMC, ANDed with kPmcKeep for
// the controller. The controls pass reads the low dword only.
ModeRead read_modes(const uint8_t *player)
{
    ModeRead r{};
    const bool input_off = field<uint8_t>(player, player::kInputEnabled) == 0;
    uint32_t taken = input_off ? 0xffffffffu : 0, above = 0;
    uint32_t cur = field<uint32_t>(player, player::kBindingMask);
    uint32_t claimers[kGateCount] = {};
    uint32_t base_claim = 0;
    const uint8_t *mode = field<const uint8_t *>(player, player::kModes);
    for (int guard = 0; mode != nullptr && guard < 32; guard++, mode = field<const uint8_t *>(mode, player_mode::kNext)) {
        const uintptr_t vtbl = field<uintptr_t>(mode, 0);
        const uint32_t m = static_cast<uint32_t>(PlayerMode_GetInputMask(mode));
        if (m != 0) cur = m & ~taken;
        const uint32_t sit = situation_of(vtbl);
        if (sit != kSituationNone) {
            r.d.situation = sit;
            r.d.mode = mode;
            base_claim = m;
            r.d.mask = cur;
            if (sit == kSituationVehicle) {
                r.d.subscription = field<uint32_t>(mode, player_mode::kSubscription);
                const uint8_t *seat = field<const uint8_t *>(mode, player_mode::kSeatController);
                r.d.seat_vtbl = seat != nullptr ? field<uintptr_t>(seat, 0) : 0;
            }
            break;
        }
        if (m == 0) continue;
        taken |= m;
        above |= m;
        const int idx = mode_index(vtbl);
        for (int g = 0; g < kGateCount; g++) {
            if (m & (1u << kGates[g].pad_id)) claimers[g] |= idx >= 0 ? 1u << idx : kUnknownMode;
        }
    }
    const bool pmc = r.d.situation == kSituationOnFoot && field<uint8_t>(player, player::kInPmc) != 0;
    if (pmc) r.d.mask &= player_mode::kPmcKeep;
    for (int g = 0; g < kGateCount; g++) {
        const uint32_t bit = 1u << kGates[g].pad_id;
        GateState &gs = r.gate[g];
        gs.on = r.d.situation != kSituationNone && (r.d.mask & bit) != 0;
        if (gs.on) continue;
        if (r.d.situation == kSituationNone) {
            gs.why = kNoBaseMode;
            continue;
        }
        if (input_off) gs.why |= kInputOff;
        if (above & bit) {
            gs.why |= kClaimedAbove;
            gs.claimers = claimers[g];
        }
        if (base_claim == 0) gs.why |= kInherited;
        else if (!(base_claim & bit)) gs.why |= kNotClaimed;
        if (pmc && !(player_mode::kPmcKeep & bit)) gs.why |= kPmc;
    }
    return r;
}

// A gate's reason as text.
void reason_text(const GateState &gs, char *out, size_t n)
{
    size_t len = 0;
    out[0] = 0;
    auto add = [&](const char *s) {
        if (len + 1 >= n) return;
        const int k = snprintf(out + len, n - len, "%s%s", len ? ", " : "", s);
        if (k > 0) len += (size_t)k < n - len ? (size_t)k : n - len - 1;
    };
    if (gs.why & kNoBaseMode) add("no base mode");
    if (gs.why & kInputOff) add("player input disabled");
    if (gs.why & kClaimedAbove) {
        char who[128] = "";
        size_t wl = 0;
        for (int i = 0; i < kModeCount; i++) {
            if (!(gs.claimers & (1u << i)) || wl + 1 >= sizeof who) continue;
            const int k = snprintf(who + wl, sizeof who - wl, "%s%s", wl ? "+" : "", kModes[i].name);
            if (k > 0) wl += (size_t)k < sizeof who - wl ? (size_t)k : sizeof who - wl - 1;
        }
        if ((gs.claimers & kUnknownMode) && wl + 1 < sizeof who)
            snprintf(who + wl, sizeof who - wl, "%sunknown mode", wl ? "+" : "");
        char s[160];
        snprintf(s, sizeof s, "claimed by %s", who);
        add(s);
    }
    if (gs.why & kNotClaimed) add("not the base mode's");
    if (gs.why & kInherited) add("base mode claims nothing (inherited mask)");
    if (gs.why & kPmc) add("PMC strip");
}

SituationDetail g_detail;
GateState g_gate[kGateCount] = {};
char g_gating[256] = "";  // Frame::gating: the disabled gates and why

const char *mode_name(const uint8_t *mode)
{
    if (mode == nullptr) return "none";
    const int i = mode_index(field<uintptr_t>(mode, 0));
    return i >= 0 ? kModes[i].name : "unknown";
}

// Logs a change of situation (a seat change too) and of each gate.
void note_situation(const ModeRead &r, uint64_t frame)
{
    const SituationDetail &d = r.d;
    if (d.situation != g_detail.situation || d.mode != g_detail.mode || d.subscription != g_detail.subscription ||
        d.seat_vtbl != g_detail.seat_vtbl) {
        char seat[80] = "";
        if (d.situation == kSituationVehicle)
            snprintf(seat, sizeof seat, ", subscription %08X, seat controller vtable %08X", d.subscription, (unsigned)d.seat_vtbl);
        MC2VR_LOG("interaction: situation %s -> %s (base mode %s %p%s; its controls see %08X) | frame %llu",
                  situation_name(g_detail.situation), situation_name(d.situation), mode_name(d.mode),
                  static_cast<const void *>(d.mode), seat, d.mask, (unsigned long long)frame);
    }
    g_detail = d;
    bool changed = false;
    for (int g = 0; g < kGateCount; g++) {
        const GateState &gs = r.gate[g];
        if (gs == g_gate[g]) continue;
        changed = true;
        if (gs.on) {
            MC2VR_LOG("interaction: %s enabled | frame %llu", kGates[g].label, (unsigned long long)frame);
        } else {
            char why[256];
            reason_text(gs, why, sizeof why);
            MC2VR_LOG("interaction: %s disabled: %s | frame %llu", kGates[g].label, why, (unsigned long long)frame);
        }
        g_gate[g] = gs;
    }
    if (!changed) return;
    size_t len = 0;
    g_gating[0] = 0;
    for (int g = 0; g < kGateCount; g++) {
        if (g_gate[g].on || len + 1 >= sizeof g_gating) continue;
        char why[200];
        reason_text(g_gate[g], why, sizeof why);
        const int k = snprintf(g_gating + len, sizeof g_gating - len, "%s%s: %s", len ? "; " : "", kGates[g].label, why);
        if (k > 0) len += (size_t)k < sizeof g_gating - len ? (size_t)k : sizeof g_gating - len - 1;
    }
}

uint8_t enabled_actions()
{
    uint8_t e = 0;
    for (int g = 0; g < kGateCount; g++) {
        if (g_gate[g].on) e |= kGates[g].action;
    }
    return e;
}

void run(Frame &f)
{
    int n = 0;
    Provider *const *list = providers(&n);
    step(f, list, n);
}

}  // namespace

const char *situation_name(uint32_t situation)
{
    switch (situation) {
    case kSituationOnFoot: return "on foot";
    case kSituationVehicleEnter: return "vehicle enter";
    case kSituationVehicle: return "vehicle";
    default: return "none";
    }
}

const SituationDetail &situation_detail() { return g_detail; }

void on_player_update(uint8_t *player)
{
    if (player == nullptr || player != Player_GetByIndex(0)) return;
    Frame f;
    f.number = hooks::frame_count();
    const ModeRead modes = read_modes(player);
    note_situation(modes, f.number);
    f.situation = g_detail.situation;
    f.enabled = enabled_actions();
    f.gating = g_gating[0] != 0 ? g_gating : nullptr;
    // The VR player (player 0's character) while its hands follow the
    // controllers (VR-only: the body is posed from the trackers).
    const uint32_t human = human_of(player);
    // Seated in a first-person seat the upper body follows the trackers too
    // (the steering wheel).
    f.active = human != 0 && (human == full_body::tracked_character() || human == full_body::seated_character());
    if (f.active) {
        f.character = human;
        full_body::StageFrame sf;
        f.stage = full_body::stage_frame(&sf);
        if (f.stage) {
            f.head = sf.head;
            f.stage_to_world = sf.stage_to_world;
        }
        f.button[static_cast<int>(Button::kUse)] = controls::command_down(tracking::Command::kUse);
        for (int h = 0; h < kHands; h++) {
            Frame::Hand &hand = f.hand[h];
            alignas(16) float m[16];
            if (Object_GetHardpointWorldMatrix(human, kPalm[h], m) > 0) {
                hand.palm_ok = true;
                hand.palm = math::load3(&m[12]);
            }
            if (f.stage) hand.grip = sf.grip[h];
            hand.grab = tracking::action(tracking::Action::kGrab, h);
            hand.fire = tracking::action(tracking::Action::kFire, h);
            hand.fire_down = hand.fire > kFireDown;
        }
    }
    run(f);
    // The visible steering wheel follows this frame's wheel angle.
    steering_wheel_object::on_frame();
    // The held guns' panels (the widget layers' in-world panels).
    gun_panels::on_frame();
}

bool on_context_action(const uint8_t *player, int *id, uint32_t *target, char *text, size_t text_size, bool *resend)
{
    *resend = false;
    const Result &r = result();
    const uint32_t human = human_of(player);
    if (human == 0 || !r.active || human != r.character) return false;
    // The game's own offer wins (enter vehicle, grapple...): the hands' prompt
    // only fills an empty slot. Re-sent when it comes back. A claimed use
    // button's prompt goes beside the hands' (or alone).
    const Prompt &claim = r.button[static_cast<int>(Button::kUse)].prompt;
    char main_buf[128], claim_buf[96];
    const char *s = *id == 0 && !r.prompt.none()
                        ? r.prompt.provider->describe(Text::kPrompt, r.prompt.kind, r.prompt.target, main_buf,
                                                      sizeof main_buf)
                        : nullptr;
    const char *c = *id == 0 && !claim.none()
                        ? claim.provider->describe(Text::kPrompt, claim.kind, claim.target, claim_buf, sizeof claim_buf)
                        : nullptr;
    if (s == nullptr && c == nullptr) {
        g_sent = Prompt{};
        g_sent_claim = Prompt{};
        return false;
    }
    if (s != nullptr && c != nullptr) snprintf(text, text_size, "%s | %s", s, c);
    else snprintf(text, text_size, "%s", s != nullptr ? s : c);
    *id = context_action::kStowHvt;
    *target = s != nullptr ? r.prompt.target : claim.target;
    if (!(r.prompt == g_sent) || !(claim == g_sent_claim)) {
        // Another prompt on the same target (an ammo add, then a draw of the
        // gun it went into) must still re-send: the store compares (id, target).
        g_sent = r.prompt;
        g_sent_claim = claim;
        *resend = true;
    }
    return true;
}

} // namespace mc2vr::interaction
