// Generic multi-surface, dual-hand 3D UI pointer & engine mouse bridge
// (docs/menus.md).
//
// Any interactive 3D UI quad in OpenXR STAGE space (tethered floating menus,
// a future handheld PDA tablet, a vehicle dashboard screen) registers a
// Surface for the frame. ui_pointer raycasts both controllers' aim poses
// independently against every registered surface (with per-hand smoothing,
// click stabilization, and trigger hysteresis), publishes independent left
// and right HandResult states for both vr/ui_compositor and any native VR UI
// consumer, and bridges the primary hand's hit into the engine's single mouse
// pipeline:
//   - g_MousePosX/Y & g_MouseButtonMask bit 0 (Scaleform NotifyMouseState),
//   - g_MouseInput +0x28/+0x2c deltas & +0x18 mode (Input_UpdateMouse ->
//     "OnMouseMove" Lua event for 2D engine dialogs),
//   - g_MouseInput +0x30 LMB edge (PlayerModePdaMenu_UpdateControls clicks).
#pragma once

#include <windows.h>

#include <cstdint>

#include "vr/vec_math.hpp"

namespace mc2vr::ui_pointer {

inline constexpr int kMaxSurfaces = 8;

struct Surface {
    uint32_t id = 0;               // stable id per surface (resets smoothing on switch)
    math::Vec3 center{};           // STAGE space
    math::Vec3 right{1, 0, 0};     // unit, left -> right
    math::Vec3 up{0, 1, 0};        // unit, bottom -> top
    math::Vec3 forward{0, 0, -1};  // unit, away from viewer (front normal = -forward)
    float half_w = 1.0f;           // metres
    float half_h = 0.5625f;        // metres
    // Mapped pixel rect in the 1920x1080 HUD layout space (u=0..1 -> x1..x2, v=0..1 -> y1..y2).
    float gui_x1 = 0.0f, gui_y1 = 0.0f, gui_x2 = 1920.0f, gui_y2 = 1080.0f;
    uint8_t hand_mask = 0x3;       // bit 0 = left hand, bit 1 = right hand (default both)
};

struct HandResult {
    bool has_ray = false;          // hand has a valid STAGE aim pose
    bool hit = false;              // hand's ray hits a registered surface
    uint32_t hit_surface_id = 0;
    float cursor_u = 0.5f;         // [0, 1] on the hit surface (smoothed)
    float cursor_v = 0.5f;         // [0, 1] on the hit surface (smoothed)
    bool trigger_down = false;     // trigger held while hitting
    bool trigger_pressed = false;  // trigger rising edge this frame while hitting
    math::Vec3 ray_origin{};       // STAGE space
    math::Vec3 ray_end{};          // STAGE space (hit point or miss clip)
};

struct Result {
    bool active = false;           // at least one interactive surface registered
    int primary_hand = 1;          // 0 = left, 1 = right (drives the engine mouse bridge)
    HandResult hand[2]{};          // independent per-hand results (0 = left, 1 = right)
};

// Update thread (reimpl/input/update_mouse.cpp via vr/ui_stage.cpp, right
// after MouseDevice_Poll): call begin_frame(), let each UI producer register
// its Surface via add_surface(), then call update(dt, now_ms). Returns true
// when the primary hand moved or 2D widget hover changed (so Input_UpdateMouse
// posts "OnMouseMove" to Lua).
void begin_frame();
void add_surface(const Surface &s);
bool update(float dt, ULONGLONG now_ms);

// Any thread: true while at least one interactive surface is active.
bool active();

// Render / any thread: copy the latest published dual-hand pointer & beam state.
void latest(Result *out);

// 10 s window report (render_dump.cpp poller).
void report_window();

}  // namespace mc2vr::ui_pointer
