// VR menu state, tethered vertical panel, and pad/stick routing — see vr_menu.hpp.

#include "vr/vr_menu.hpp"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdint>

#include "game/menu.hpp"
#include "game/player.hpp"
#include "log.hpp"
#include "vr/hud.hpp"
#include "vr/pda_handheld.hpp"
#include "vr/render_size.hpp"
#include "vr/tracking.hpp"
#include "vr/ui_pointer.hpp"

namespace mc2vr::vr_menu {

namespace {

using math::Vec3;

constexpr float kPi = 3.14159265358979f;
constexpr float kDegToRad = kPi / 180.0f;

// Tethered panel comfort parameters (all in STAGE space).
// Panel half-width is 32.5 deg; a 36 deg yaw deadzone lets the user scan from
// edge to edge without the menu sliding away, while larger turns glide it in.
constexpr float kYawDeadzoneRad = 36.0f * kDegToRad;
constexpr float kPosDeadzoneHoriz = 0.25f;  // metres
constexpr float kPosDeadzoneVert = 0.15f;   // metres
constexpr float kFollowSpeed = 5.0f;        // 1/s exponential ease
constexpr ULONGLONG kSubmenuGraceMs = 500;  // keep anchor across brief submenu gaps

// Stick / button thresholds.
constexpr float kStickDeadZone = 0.15f;
constexpr float kButtonDown = 0.5f;
constexpr ULONGLONG kLongPressMs = 450;     // Left B hold threshold -> Pause

const char *kind_name(MenuKind k)
{
    switch (k) {
    case MenuKind::None: return "none";
    case MenuKind::Loading: return "loading";
    case MenuKind::Shell: return "shell";
    case MenuKind::Pause: return "pause";
    case MenuKind::Pda: return "pda";
    case MenuKind::InGameDialog: return "ingame_dialog";
    }
    return "?";
}

bool is_interactive_kind(MenuKind k)
{
    return k == MenuKind::Shell || k == MenuKind::Pause || k == MenuKind::Pda || k == MenuKind::InGameDialog;
}

float wrap_pi(float a)
{
    while (a > kPi) a -= 2.0f * kPi;
    while (a < -kPi) a += 2.0f * kPi;
    return a;
}

MenuKind detect_kind()
{
    using namespace game;
    const uint8_t *const flow = g_GameFlowState::get();
    const uint32_t hash = flow != nullptr ? *reinterpret_cast<const uint32_t *>(flow + game_flow::kHashOffset) : 0;

    if (hash == game_flow::kShell || hash == game_flow::kModalShell) return MenuKind::Shell;
    if (hash == game_flow::kPause || g_PauseFlashWidget::get() != nullptr) return MenuKind::Pause;
    if (hash == game_flow::kPda || g_PdaActivePlayer::get() != nullptr) return MenuKind::Pda;
    if (hash == game_flow::kLoading || hash == game_flow::kStreaming || hash == game_flow::kPrecache ||
        hash == game_flow::kAttract || hash == game_flow::kIntro) {
        return MenuKind::Loading;
    }
    if (hash == game_flow::kInGame) {
        const uint8_t *const player = Player_GetByIndex(0);
        if (player != nullptr) {
            const uint8_t *const mode = *reinterpret_cast<const uint8_t *const *>(player + player::kPdaMenuMode);
            if (mode != nullptr && mode[player_mode::kPdaMenuDialogFlag] != 0) {
                return MenuKind::InGameDialog;
            }
        }
        if (g_UiMouseEnabled::get() != 0) return MenuKind::InGameDialog;
        const uint8_t *const mouse = g_MouseInput::get();
        if (mouse != nullptr && *reinterpret_cast<const int32_t *>(mouse + mouse_input::kCursorVisible) != 0) {
            return MenuKind::InGameDialog;
        }
    }
    return MenuKind::None;
}

// ---- update-thread state ----
std::atomic<bool> g_interactive_flag{false};
MenuKind g_kind = MenuKind::None;

// Tethered panel anchor in STAGE space.
bool g_anchored = false;
Vec3 g_origin{};
float g_yaw = 0.0f;
ULONGLONG g_last_active_ms = 0;

// Pad / button state (Left B short=PDA / long=Pause / in-menu=Back; Right A confirm).
bool g_menu_btn_down = false;
bool g_menu_btn_was_in_menu = false;
bool g_menu_btn_long_fired = false;
ULONGLONG g_menu_btn_press_ms = 0;
bool g_confirm_armed = false;  // disarmed on menu entry so held Use (A) doesn't instant-click

// Published panel pose (update thread writes, render thread reads).
SRWLOCK g_panel_lock = SRWLOCK_INIT;
Panel g_published{};

// Window stats.
std::atomic<uint32_t> g_frames_active{0}, g_stick_frames{0};
std::atomic<uint32_t> g_pda_opens{0}, g_pause_opens{0}, g_back_presses{0}, g_confirm_presses{0};

void panel_basis(float yaw, Vec3 *forward, Vec3 *right, Vec3 *up)
{
    const float s = std::sin(yaw), c = std::cos(yaw);
    *forward = Vec3{-s, 0.0f, -c};
    *right = Vec3{c, 0.0f, -s};
    *up = Vec3{0.0f, 1.0f, 0.0f};
}

bool head_yaw_from_rot(math::Quat rot, float *out_yaw)
{
    const Vec3 f = math::rotate(rot, Vec3{0.0f, 0.0f, -1.0f});
    if (f.x * f.x + f.z * f.z < 0.01f) return false;
    *out_yaw = std::atan2(-f.x, -f.z);
    return true;
}

void update_anchor(const tracking::Pose &head, float dt, ULONGLONG now_ms)
{
    const bool valid = (head.flags & tracking::kValid) == tracking::kValid;
    if (!valid) return;

    float hyaw = g_yaw;
    const bool have_yaw = head_yaw_from_rot(head.rot, &hyaw);

    const bool snap = !g_anchored || (g_last_active_ms != 0 && now_ms - g_last_active_ms > kSubmenuGraceMs);
    if (snap) {
        g_origin = head.pos;
        if (have_yaw) g_yaw = hyaw;
        g_anchored = true;
        return;
    }

    const float alpha = 1.0f - std::exp(-dt * kFollowSpeed);

    // Comfort yaw deadzone: follow only once head yaw leaves +/-kYawDeadzoneRad.
    if (have_yaw) {
        const float dy = wrap_pi(hyaw - g_yaw);
        if (std::fabs(dy) > kYawDeadzoneRad) {
            const float target = wrap_pi(hyaw - (dy > 0.0f ? kYawDeadzoneRad : -kYawDeadzoneRad));
            g_yaw = wrap_pi(g_yaw + wrap_pi(target - g_yaw) * alpha);
        }
    }

    // Gentle translation deadzone so leaning in doesn't push the panel away.
    const float dx = head.pos.x - g_origin.x;
    const float dz = head.pos.z - g_origin.z;
    const float hdist = std::sqrt(dx * dx + dz * dz);
    if (hdist > kPosDeadzoneHoriz) {
        const float excess = hdist - kPosDeadzoneHoriz;
        const float step = excess * alpha / hdist;
        g_origin.x += dx * step;
        g_origin.z += dz * step;
    }
    const float dy_pos = head.pos.y - g_origin.y;
    if (std::fabs(dy_pos) > kPosDeadzoneVert) {
        const float target_y = head.pos.y - (dy_pos > 0.0f ? kPosDeadzoneVert : -kPosDeadzoneVert);
        g_origin.y += (target_y - g_origin.y) * alpha;
    }
}

void publish_panel(const Panel &p)
{
    AcquireSRWLockExclusive(&g_panel_lock);
    g_published = p;
    ReleaseSRWLockExclusive(&g_panel_lock);
}

void write_pad_byte(game::PadState *pad, int id, uint8_t v, bool *injected)
{
    if (v == 0) return;
    if (v > pad->value[id]) pad->value[id] = v;
    *injected = true;
}

uint8_t axis_to_byte(float mag)
{
    if (mag <= 0.0f) return 0;
    const int v = (int)(std::fmin(1.0f, mag) * 255.0f + 0.5f);
    return (uint8_t)(v > 255 ? 255 : v);
}

tracking::Vec2 apply_deadzone(tracking::Vec2 v)
{
    const float len = std::sqrt(v.x * v.x + v.y * v.y);
    if (!(len > kStickDeadZone)) return {};
    const float out = std::fmin(1.0f, (len - kStickDeadZone) / (1.0f - kStickDeadZone));
    return {v.x * out / len, v.y * out / len};
}

void merge_stick(game::PadState *pad, tracking::Vec2 stick, int id_left, int id_right, int id_up, int id_down,
                 bool cardinal_bias, bool *injected)
{
    if (stick.x == 0.0f && stick.y == 0.0f) return;
    float sx = stick.x, sy = stick.y;
    if (cardinal_bias) {
        // Keep vertical scrolling from firing accidental horizontal tab moves
        // (and vice versa) when pushing slightly off-axis in discrete menus.
        const float ax = std::fabs(sx), ay = std::fabs(sy);
        if (ax > ay && ay < 0.65f * ax) sy = 0.0f;
        else if (ay > ax && ax < 0.65f * ay) sx = 0.0f;
    }
    if (sx < 0.0f) write_pad_byte(pad, id_left, axis_to_byte(-sx), injected);
    else if (sx > 0.0f) write_pad_byte(pad, id_right, axis_to_byte(sx), injected);
    if (sy > 0.0f) write_pad_byte(pad, id_up, axis_to_byte(sy), injected);
    else if (sy < 0.0f) write_pad_byte(pad, id_down, axis_to_byte(-sy), injected);
}

}  // namespace

bool interactive()
{
    return g_interactive_flag.load(std::memory_order_acquire);
}

void panel(Panel *out)
{
    AcquireSRWLockShared(&g_panel_lock);
    *out = g_published;
    ReleaseSRWLockShared(&g_panel_lock);
}

void on_pad_bytes(game::PadState *pad)
{
    if (pad != game::g_PadStates::data()) return;  // pad 0 only
    const bool hmd = render_size::hmd_in_use();
    if (!hmd) {
        g_menu_btn_down = false;
        g_menu_btn_was_in_menu = false;
        g_menu_btn_long_fired = false;
        g_confirm_armed = false;
        return;
    }

    const MenuKind kind = detect_kind();
    const bool in_menu = is_interactive_kind(kind);
    const ULONGLONG now_ms = GetTickCount64();
    bool injected = false;

    // ---- Left controller B (Command::kMenu) ----
    // Outside interactive menus (gameplay): short press -> PDA (BACK 0x18),
    // long press -> Pause (START 0x17). Inside interactive menus: press -> Back
    // / Exit (B 8).
    const bool btn_now = tracking::command(tracking::Command::kMenu).x > kButtonDown;
    const bool btn_pressed = btn_now && !g_menu_btn_down;
    const bool btn_released = !btn_now && g_menu_btn_down;
    g_menu_btn_down = btn_now;

    if (btn_pressed) {
        g_menu_btn_press_ms = now_ms;
        g_menu_btn_long_fired = false;
        g_menu_btn_was_in_menu = in_menu;
        if (in_menu) {
            g_back_presses.fetch_add(1, std::memory_order_relaxed);
        }
    }

    if (in_menu) {
        // Inside interactive menus, Left B backs out / exits:
        //   - PDA (topbar.gfx): B (pad id 8 / VK_SHIFT) cannot close the PDA from
        //     Map/Support/Database top level (topbarSelect is false and the tabs
        //     beep or ignore it); BACK (0x18 -> TogglePDA) is the engine's own
        //     PDA close toggle.
        //   - Main Menu, Pause, and all NPC dialogs/shops/garage/transit: B (8)
        //     is the standard controller cancel / back button.
        if (btn_now && g_menu_btn_was_in_menu) {
            const int back_id = (kind == MenuKind::Pda) ? game::pad_id::kBack : game::pad_id::kB;
            write_pad_byte(pad, back_id, 0xff, &injected);
        }
    } else if (kind == MenuKind::None) {
        // Gameplay: only trigger PDA / Pause when a player exists.
        const uint8_t *const player = game::Player_GetByIndex(0);
        const bool have_player = player != nullptr &&
                                 *reinterpret_cast<const uint32_t *>(player + game::player::kHuman) != 0;
        if (have_player && !g_menu_btn_was_in_menu) {
            if (btn_now && !g_menu_btn_long_fired && (now_ms - g_menu_btn_press_ms >= kLongPressMs)) {
                write_pad_byte(pad, game::pad_id::kStart, 0xff, &injected);
                g_menu_btn_long_fired = true;
                g_pause_opens.fetch_add(1, std::memory_order_relaxed);
            } else if (btn_released && !g_menu_btn_long_fired) {
                write_pad_byte(pad, game::pad_id::kBack, 0xff, &injected);
                g_pda_opens.fetch_add(1, std::memory_order_relaxed);
            }
        }
    }
    if (btn_released) {
        g_menu_btn_was_in_menu = false;
        g_menu_btn_long_fired = false;
    }

    // ---- In-menu stick navigation & right-A confirm ----
    if (!in_menu) {
        g_confirm_armed = false;
    } else {
        // On PC without an XInput controller, ensure Shell doesn't stall with
        // g_ActivePadIndex == -1.
        if (kind == MenuKind::Shell && game::g_ActivePadIndex::get() < 0) {
            game::g_ActivePadIndex::set(0);
        }

        // Left stick -> menu motion (cardinal-biased in discrete menus, full
        // 360 analog in PDA so map/transit panning stays smooth).
        const tracking::Vec2 move = apply_deadzone(tracking::command(tracking::Command::kMove));
        if (move.x != 0.0f || move.y != 0.0f) {
            merge_stick(pad, move, game::pad_id::kMoveLeft, game::pad_id::kMoveRight, game::pad_id::kMoveUp,
                        game::pad_id::kMoveDown, kind != MenuKind::Pda, &injected);
            g_stick_frames.fetch_add(1, std::memory_order_relaxed);
        }

        // Right stick -> PDA map zoom / secondary analog while in PDA.
        if (kind == MenuKind::Pda) {
            const tracking::Vec2 turn = apply_deadzone(tracking::command(tracking::Command::kTurn));
            if (turn.x != 0.0f || turn.y != 0.0f) {
                merge_stick(pad, turn, game::pad_id::kLookLeft, game::pad_id::kLookRight, game::pad_id::kLookUp,
                            game::pad_id::kLookDown, false, &injected);
            }
        }

        // Right A (current use bind, right hand kPrimary) -> Confirm (pad id 6).
        // Disarmed on menu entry until released so pressing Use to talk to an
        // NPC doesn't immediately confirm option #1.
        const bool right_a = tracking::action(tracking::Action::kPrimary, 1) > kButtonDown;
        if (!right_a) {
            g_confirm_armed = true;
        } else if (g_confirm_armed) {
            if ((pad->held & (uint64_t{1} << game::pad_id::kA)) == 0) {
                g_confirm_presses.fetch_add(1, std::memory_order_relaxed);
            }
            write_pad_byte(pad, game::pad_id::kA, 0xff, &injected);
        }
    }

    // PadState_UpdateMasks checks g_PadAnyInput when a newly pressed bit is
    // seen; mark it so injected VR menu input never unlatches the pad.
    if (injected) {
        game::g_PadAnyInput::set(1);
    }
}

void update_panel(float dt, ULONGLONG now_ms)
{
    const bool hmd = render_size::hmd_in_use();
    const MenuKind prev_kind = g_kind;
    const MenuKind kind = hmd ? detect_kind() : MenuKind::None;
    const bool handheld_pda = kind == MenuKind::Pda && pda_handheld::active();
    const bool panel_on = kind != MenuKind::None && !handheld_pda;
    const bool inter = is_interactive_kind(kind);

    if (kind != prev_kind) {
        MC2VR_LOG("vr_menu: state %s -> %s", kind_name(prev_kind), kind_name(kind));
        g_kind = kind;
    }
    g_interactive_flag.store(inter, std::memory_order_release);

    Panel p{};
    p.kind = kind;
    p.active = panel_on;
    p.interactive = panel_on && inter;

    if (kind != MenuKind::None) {
        g_frames_active.fetch_add(1, std::memory_order_relaxed);
    }
    if (panel_on) {
        tracking::Located loc{};
        if (tracking::latest_located(&loc)) {
            update_anchor(loc.pose[tracking::kHead], dt, now_ms);
        }
        g_last_active_ms = now_ms;

        if (g_anchored) {
            Vec3 forward, right, up;
            panel_basis(g_yaw, &forward, &right, &up);
            const Vec3 center = g_origin + forward * kPanelDistance;
            const float hw = kPanelDistance * std::tan(0.5f * kPanelWidthDeg * kDegToRad);
            const float hh = hw * ((float)hud::kLayoutH / (float)hud::kLayoutW);

            p.center = center;
            p.right = right;
            p.up = up;
            p.forward = forward;
            p.half_w = hw;
            p.half_h = hh;

            if (inter) {
                ui_pointer::Surface surf{};
                surf.id = kSurfaceId;
                surf.center = center;
                surf.right = right;
                surf.up = up;
                surf.forward = forward;
                surf.half_w = hw;
                surf.half_h = hh;
                surf.gui_x1 = 0.0f;
                surf.gui_y1 = 0.0f;
                surf.gui_x2 = (float)hud::kLayoutW;
                surf.gui_y2 = (float)hud::kLayoutH;
                ui_pointer::add_surface(surf);
            }
        } else {
            p.active = false;
            p.interactive = false;
        }
    }

    publish_panel(p);
}

void report_window()
{
    const uint32_t active = g_frames_active.exchange(0);
    const uint32_t pda = g_pda_opens.exchange(0);
    const uint32_t pause = g_pause_opens.exchange(0);
    const uint32_t stick = g_stick_frames.exchange(0);
    const uint32_t back = g_back_presses.exchange(0);
    const uint32_t confirm = g_confirm_presses.exchange(0);
    if (active == 0 && pda == 0 && pause == 0) return;
    MC2VR_LOG("vr_menu: kind=%s active=%u stick=%u | confirm=%u back=%u | open pda=%u pause=%u",
              kind_name(g_kind), active, stick, confirm, back, pda, pause);
}

}  // namespace mc2vr::vr_menu
