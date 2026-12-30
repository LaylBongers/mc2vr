// Handheld VR PDA (docs/menus.md): mounts the interactive PDA Flash UI onto a
// 3D tablet model resolved from template "MC2VR PDA" (Template_FindByNameHash),
// its [VrDisplay] component, and its model's GripHardpoint / ScreenHardpoint
// nodes, attached to the player's stock left palm (kLeftPalm, FA761573) via
// inverse(GripHardpoint), while the right hand points and clicks on it via
// vr/ui_pointer (kSurfaceId = 2) when Interactive != 0.
//
// Active while pda_mode=handheld (default), HMD/layers are active, a PDA Flash
// widget is open (g_PdaActivePlayer, or g_PdaRegisteredWidget in kPda flow for
// PMC HQ interiors where nFakePlayerX clears g_PdaActivePlayer; excludes
// oTransit), the player character is tracked on foot or in a first-person
// vehicle seat, and the "MC2VR PDA" template carries a valid [VrDisplay] row.
// Keeps world time unpaused (like multiplayer PDA) while active; otherwise
// falls back cleanly to vr_menu's tethered vertical panel.
#pragma once

#include <cstdint>

#include "vr/vec_math.hpp"

namespace mc2vr::pda_handheld {

inline constexpr uint32_t kSurfaceId = 2;

// Latest WORLD-space pose of the handheld PDA's screen quad (published on the
// update thread from kLeftPalm x inverse(GripHardpoint) x ScreenHardpoint,
// consumed on the render thread by ui_stage for the Space::World cursor dot
// overlay). `forward` is the screen's front normal (+Z of ScreenHardpoint,
// pointing toward the viewer).
struct ScreenPose {
    math::Vec3 center{};
    math::Vec3 right{1, 0, 0};
    math::Vec3 up{0, 1, 0};
    math::Vec3 forward{0, 0, 1};
    float half_w = 0.0f;
    float half_h = 0.0f;
    bool valid = false;
};

// conf pda_mode=handheld|screen (default handheld).
bool set_mode(const char *value);

// Any thread: true while handheld PDA mode is active this frame.
bool active();

// Any thread (render thread in ui_stage::draw): lock-free seqlock copy of the
// latest WORLD-space screen pose. Returns true when a valid pose was copied.
bool screen_pose(ScreenPose *out);

// Update thread (interaction_game::on_player_update, alongside hand_panels):
// keeps world time unpaused while in kPda flow, manages kPda layer wanted bit,
// Flash widget tagging, fullscreen backdrop (oBg) suppression, left-hand weapon
// hiding, and the 3D PDA model lifecycle.
void on_frame();

// Update thread (ui_stage::on_mouse_poll, after vr_menu::update_panel and
// before ui_pointer::update): maps the PDA's exact world-space screen pose
// into STAGE space for ui_pointer (right hand only, when VrDisplay.Interactive)
// and publishes the world-space ScreenPose for the render thread.
void update_surface();

// Update thread (weapons::on_before_attachments, after full_body::on_pose and
// before AttachSys): resolves pending hardpoints, keeps RuntimePhysicalLink on
// kLeftPalm with inverse(GripHardpoint), refreshes the published world-space
// ScreenPose from this frame's freshly posed kLeftPalm (zero-frame cursor lag),
// and queues the vehicle root while seated.
void on_before_attachments();

// 10 s window report (render_dump.cpp poller).
void report_window();

}  // namespace mc2vr::pda_handheld
