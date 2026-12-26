// VR controls — see controls.hpp.

#include "vr/controls.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>

#include "game/character.hpp"
#include "game/player.hpp"
#include "game/weapons.hpp"
#include "hooks/frame_tick.hpp"
#include "log.hpp"
#include "reimpl/physics/human_commands.hpp"
#include "vr/interaction.hpp"
#include "vr/interaction_game.hpp"
#include "vr/tracking.hpp"

namespace mc2vr::controls {

namespace {

constexpr float kPi = 3.14159265358979f;

// ---- the pad binding: the designator's trigger ------------------------------------------------

// The right hand is suspended by a stock item: the interaction system left it
// to the game's own controls (the airstrike designator, a temporary weapon,
// vr/weapons_provider.cpp). VR slot guns are fired per hand by the
// interaction system, and feeding RT for them would make the stock
// controller also pull inv +0's trigger (docs/weapons.md "Two hands").
bool right_hand_stock_item()
{
    const interaction::Result &r = interaction::result();
    return r.active && r.hand[interaction::kRight].suspended.why == interaction::Suspension::kStockItem;
}

uint8_t to_byte(float v)
{
    if (!(v > 0.0f)) return 0;
    if (v >= 1.0f) return 255;
    return (uint8_t)(v * 255.0f + 0.5f);
}

// ---- the commands' frame sample -----------------------------------------------------------------

// The move stick's radial dead zone (the share of full deflection that reads
// as rest; the rest rescaled to 0..1). OpenXR runtimes don't reliably apply
// one; the engine's dead zone is its device read's (PadState_ReadDevice, per
// axis), which the VR command doesn't pass through.
constexpr float kStickDeadZone = 0.15f;
// A one-axis command is down above this (the pad layer's threshold, byte > 0x80).
constexpr float kDown = 0.5f;
// Snap turn: a push of the turn stick past kSnapPress turns once; it re-arms
// when the stick comes back under kSnapRelease.
constexpr float kSnapPress = 0.7f;
constexpr float kSnapRelease = 0.3f;
float g_snap_deg = 45.0f;  // conf snap_turn_deg

// A one-axis command as a button: down above kDown, its edges this frame.
struct Button {
    bool down = false, pressed = false, released = false;
    void sample(float v)
    {
        const bool was = down;
        down = v > kDown;
        pressed = down && !was;
        released = !down && was;
    }
};

// Update thread: this frame's sample (Input_FrameUpdate), read by the
// player's controllers and the camera later in the frame.
struct Sample {
    tracking::Vec2 move;       // past the dead zone, x right, y forward
    Button use, sprint;        // the use button (id 5, Y), the sprint button (id 0x13, L3)
    float snap = 0.0f;         // this frame's turn, radians (taken once)
};
Sample g_sample;
int g_snap_side = 0;  // the side held past kSnapPress (0: re-armed)
// The sprint button turned a sprint off: it isn't the L3 block's while held.
bool g_sprint_off_held = false;

// Window stats (update thread writes, poller reads).
std::atomic<uint32_t> g_frames{0}, g_rt_down{0}, g_move_frames{0}, g_move_answered{0}, g_use_presses{0},
    g_use_answered{0}, g_use_withheld{0}, g_sprint_presses{0}, g_sprint_answered{0}, g_sprint_offs{0}, g_snaps{0}, g_snaps_taken{0},
    g_snaps_gated{0};

// Ends the player's sprint: the sprint-off character command
// (reimpl/physics/human_commands.hpp), posted as the controller posts its
// sprint, drained with it before the physics step.
void post_sprint_off(uint32_t human)
{
    game::CharCmd cmd{human, game::char_cmd::kSprintOff, {}, 0};
    const float *f = reinterpret_cast<const float *>(game::g_StanceCommandFloats);
    for (int i = 0; i < 3; i++) cmd.v[i] = f[i];
    game::CharCmdQueue_Post(&cmd);
}

// The button standing in for a logical pad id, or none.
const Button *button_for(int pad_id);

tracking::Vec2 dead_zone(tracking::Vec2 v)
{
    const float len = std::sqrt(v.x * v.x + v.y * v.y);
    if (!(len > kStickDeadZone)) return {};
    const float out = std::fmin(1.0f, (len - kStickDeadZone) / (1.0f - kStickDeadZone));
    return {v.x * out / len, v.y * out / len};
}

void sample()
{
    g_sample.move = dead_zone(tracking::command(tracking::Command::kMove));
    g_sample.use.sample(tracking::command(tracking::Command::kUse).x);
    g_sample.sprint.sample(tracking::command(tracking::Command::kSprint).x);
    // The sprint button toggles: a click while the engine's sprint is on
    // ends it (and isn't the L3 block's: it would re-arm the sprint); a click
    // otherwise is the L3 press that starts it.
    if (!g_sample.sprint.down) g_sprint_off_held = false;
    if (g_sample.sprint.pressed && reimpl::player_sprinting()) {
        const uint8_t *player = game::Player_GetByIndex(0);
        post_sprint_off(*reinterpret_cast<const uint32_t *>(player + game::player::kHuman));
        g_sample.sprint.pressed = false;
        g_sprint_off_held = true;
        g_sprint_offs.fetch_add(1, std::memory_order_relaxed);
    }
    if (g_sample.move.x != 0.0f || g_sample.move.y != 0.0f) g_move_frames.fetch_add(1, std::memory_order_relaxed);
    if (g_sample.use.pressed) g_use_presses.fetch_add(1, std::memory_order_relaxed);
    if (g_sample.sprint.pressed) g_sprint_presses.fetch_add(1, std::memory_order_relaxed);

    // Snap turn: an edge with hysteresis. A right turn is a smaller yaw:
    // CamHuman's rotation is RotationY(yaw + π) in a right-handed world with
    // +X to the left (docs/first_person_camera.md).
    const float x = tracking::command(tracking::Command::kTurn).x;
    g_sample.snap = 0.0f;
    if (g_snap_side != 0) {
        if (std::fabs(x) < kSnapRelease) g_snap_side = 0;
    } else if (std::fabs(x) > kSnapPress) {
        g_snap_side = x > 0.0f ? 1 : -1;
        g_sample.snap = -(float)g_snap_side * g_snap_deg * (kPi / 180.0f);
        g_snaps.fetch_add(1, std::memory_order_relaxed);
    }
}

} // namespace

bool set_snap_turn(const char *value)
{
    char *end = nullptr;
    const float deg = std::strtof(value, &end);
    if (end == value || *end != '\0' || !(deg >= 10.0f && deg <= 90.0f)) return false;
    g_snap_deg = deg;
    return true;
}

void on_pad_bytes(game::PadState *pad)
{
    uint8_t *player = game::Player_GetByIndex(0);
    if (player == nullptr || *reinterpret_cast<uint32_t *>(player + game::player::kHuman) == 0) {
        g_sample = Sample{};
        return;
    }
    if (*reinterpret_cast<game::PadState **>(player + game::player::kPadState) != pad) return;
    g_frames.fetch_add(1, std::memory_order_relaxed);
    sample();
    if (right_hand_stock_item()) {
        uint8_t &v = pad->value[game::pad_id::kRT];
        v = std::max(v, to_byte(tracking::action(tracking::Action::kFire, 1)));
        if (v > 0x80) g_rt_down.fetch_add(1, std::memory_order_relaxed);
    }
}

bool is_vr_player(const game::InputBinding *binding)
{
    const uint8_t *player = game::Player_GetByIndex(0);
    return player != nullptr && binding == reinterpret_cast<const game::InputBinding *>(player + game::player::kBinding);
}

float move_axis(int id_pos, int id_neg)
{
    float v = 0.0f;
    if (id_pos == game::pad_id::kMoveLeft && id_neg == game::pad_id::kMoveRight) v = -g_sample.move.x;
    if (id_pos == game::pad_id::kMoveUp && id_neg == game::pad_id::kMoveDown) v = g_sample.move.y;
    if (v != 0.0f) g_move_answered.fetch_add(1, std::memory_order_relaxed);
    return v;
}

namespace {
// The use button is the interaction system's while a claim took its press
// (interaction::button_taken): the stock queries don't see that press, its
// holding or its release.
bool use_taken()
{
    return interaction::button_taken(interaction::Button::kUse, hooks::frame_count());
}
const Button *button_for(int pad_id)
{
    if (pad_id == game::pad_id::kY) return &g_sample.use;
    if (pad_id == game::pad_id::kL3) return &g_sample.sprint;
    return nullptr;
}
void count_answer(int pad_id)
{
    (pad_id == game::pad_id::kY ? g_use_answered : g_sprint_answered).fetch_add(1, std::memory_order_relaxed);
}
} // namespace

bool button_pressed(int pad_id)
{
    const Button *b = button_for(pad_id);
    if (b == nullptr || !b->pressed) return false;
    if (pad_id == game::pad_id::kY && use_taken()) {
        g_use_withheld.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    count_answer(pad_id);
    return true;
}

bool button_released(int pad_id)
{
    const Button *b = button_for(pad_id);
    return b != nullptr && b->released && !(pad_id == game::pad_id::kY && use_taken());
}

bool button_down(int pad_id)
{
    const Button *b = button_for(pad_id);
    if (pad_id == game::pad_id::kL3 && g_sprint_off_held) return false;
    return b != nullptr && b->down && !(pad_id == game::pad_id::kY && use_taken());
}

bool command_down(tracking::Command c)
{
    if (c == tracking::Command::kUse) return g_sample.use.down;
    if (c == tracking::Command::kSprint) return g_sample.sprint.down;
    return false;
}

bool end_sprint()
{
    if (!reimpl::player_sprinting()) return false;
    const uint8_t *player = game::Player_GetByIndex(0);
    if (player == nullptr) return false;
    post_sprint_off(*reinterpret_cast<const uint32_t *>(player + game::player::kHuman));
    g_sprint_off_held = true;  // cleared by the sample once the button is up
    g_sprint_offs.fetch_add(1, std::memory_order_relaxed);
    return true;
}

float take_snap_turn()
{
    const float t = g_sample.snap;
    g_sample.snap = 0.0f;
    if (t == 0.0f) return 0.0f;
    // Gated like the look stick it stands beside: the base mode's controls
    // see both look-turn ids (Input_GetAxis(0xe, 0xd) needs both), by the
    // engine's rule (vr/interaction_game read_modes).
    const uint32_t look = (1u << game::pad_id::kLookLeft) | (1u << game::pad_id::kLookRight);
    if ((interaction::situation_detail().mask & look) != look) {
        g_snaps_gated.fetch_add(1, std::memory_order_relaxed);
        return 0.0f;
    }
    g_snaps_taken.fetch_add(1, std::memory_order_relaxed);
    return t;
}

void report_window()
{
    const uint32_t frames = g_frames.exchange(0);
    if (frames == 0) return;
    MC2VR_LOG("controls: frames=%u | move out of dead zone %u, answered on-foot reads %u | use presses %u, answered %u, "
              "withheld (claimed) %u "
              "| sprint presses %u, answered %u, turned off %u | snap turns %u (taken %u, gated %u, %.0f deg) | right fire -> RT (right "
              "hand: stock item) down %u",
              frames, g_move_frames.exchange(0), g_move_answered.exchange(0), g_use_presses.exchange(0),
              g_use_answered.exchange(0), g_use_withheld.exchange(0), g_sprint_presses.exchange(0), g_sprint_answered.exchange(0), g_sprint_offs.exchange(0), g_snaps.exchange(0), g_snaps_taken.exchange(0), g_snaps_gated.exchange(0),
              g_snap_deg, g_rt_down.exchange(0));
}

} // namespace mc2vr::controls
