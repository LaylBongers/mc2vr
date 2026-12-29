// VR menu state detection, tethered vertical panel pose, and pad/stick routing
// (docs/menus.md, docs/reverse_engineering/menus.md).
//
// Covers the four primary menu contexts (Main Menu / Shell, Escape / Pause,
// PDA, and in-game NPC interaction dialogs / shops / garage / transit) plus
// non-interactive loading/intro screens:
//   - Presentation: vertical tethered panel in OpenXR STAGE space (fixed 1.8 m
//     distance, 65 deg wide, always upright with a comfort yaw/position
//     deadzone), composited by vr/ui_compositor.
//   - Point-and-click: registers the menu panel as an interactive surface with
//     vr/ui_pointer (multi-surface raycast + engine mouse/LMB bridge).
//   - Navigation & menu buttons (PadState_UpdateMasks, pad 0):
//       * Left stick (kMove) -> pad 9..0xc (cardinal-biased in discrete menus,
//         full 360 analog in PDA/transit maps); right stick -> 0xd..0x10 in PDA.
//       * Right A (kPrimary, right hand) -> A confirm (pad id 6) while in menu.
//       * Left B (kMenu): outside menu, short press = PDA (BACK 0x18), long
//         press = Pause (START 0x17); inside menu, press = Back / Exit (BACK
//         in PDA, B in Shell/Pause/InGameDialog).
#pragma once

#include <windows.h>

#include <cstdint>

#include "game/input.hpp"
#include "vr/vec_math.hpp"

namespace mc2vr::vr_menu {

enum class MenuKind : uint8_t {
    None = 0,
    Loading,       // Loading / Streaming / Precache / Attract / Intro (vertical panel, non-interactive)
    Shell,         // Main Menu / Modal Shell
    Pause,         // Escape / Pause menu
    Pda,           // PDA menu (+ map tab)
    InGameDialog,  // NPC dialogs, briefings, numeric box, shops, garage, transit
};

// Fixed panel geometry (no conf options).
inline constexpr float kPanelDistance = 1.8f;    // metres from viewer reference origin
inline constexpr float kPanelWidthDeg = 65.0f;   // horizontal angular width
inline constexpr uint32_t kSurfaceId = 1;        // ui_pointer::Surface::id for the menu panel

// Tethered panel pose published on the update thread and consumed on the
// render thread to enqueue the menu quad in vr/ui_compositor.
struct Panel {
    bool active = false;
    bool interactive = false;
    MenuKind kind = MenuKind::None;
    math::Vec3 center{};
    math::Vec3 right{1, 0, 0};
    math::Vec3 up{0, 1, 0};
    math::Vec3 forward{0, 0, -1};
    float half_w = 1.0f;
    float half_h = 0.5625f;
};

// Any thread: true while an interactive VR menu owns input (gates interaction_game).
bool interactive();

// Render thread: copy the latest published tethered menu panel pose.
void panel(Panel *out);

// Update thread (PadState_UpdateMasks, pad 0 only): inject left-stick menu
// motion, right-A confirm, and left-B PDA / Pause / Back into pad 0's bytes.
void on_pad_bytes(game::PadState *pad);

// Update thread (called by vr/ui_stage.cpp between ui_pointer::begin_frame()
// and ui_pointer::update()): updates menu state and tethered vertical panel
// pose, and registers the menu surface with vr/ui_pointer when interactive.
void update_panel(float dt, ULONGLONG now_ms);

// 10 s window report (render_dump.cpp poller).
void report_window();

}  // namespace mc2vr::vr_menu
