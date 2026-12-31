// VR Satellite Designator: routes CamPda to g_CameraTable slot 1 while keeping
// player 0's VR eyes grounded on CamHuman/CamCar in slot 0, redirects satellite
// targeting & Lua camera queries to slot 1, keeps the VR eyes full-color by
// suppressing Graphics.SetBoundaryEffect during satellite mode, applies the
// [VrDisplay] palm attachment to the held tablet, tags "Satellite overlay" onto
// gui_layers::kPda, routes left-stick panning + holding-hand Use (minigame RT
// pulse), and handles clean cancellation on grip release / damage.
#pragma once

#include <cstdint>

namespace mc2vr::game {
struct Cam;
struct PadState;
}

namespace mc2vr::satellite_designator {

inline constexpr int kCameraSlot = 1;

// True when HMD is in use, handheld PDA mode is not active, and local player 0
// has an active PlayerModePda (player + 0x1a8 != nullptr).
bool active();

// Returns PlayerModePda's CamPda (mode + 0x0c) while active(), else nullptr.
void *cam_pda();

// True when Player_SelectViewMode should route PlayerModePda's camera to slot 1
// instead of player 0's slot 0.
bool route_to_slot1(const uint8_t *player);

// True when active() and g_CameraTable[kCameraSlot].camera holds the active CamPda.
bool slot1_ready();

// True when slot1_ready() and g_CameraTable[kCameraSlot]'s active entry matrix
// has been filled with a non-degenerate forward vector by CameraTable_FillLoop.
bool slot1_entry_ready();

// Returns &g_CameraTable[kCameraSlot] when g_pCameraManager is valid, else nullptr.
void *slot1_record();

// Called by reimpl::Player_SelectViewMode for local player 0: assigns pda_cam
// to slot 1 (and activates it from slot 0's camera pose so CamPda inherits yaw),
// or clears slot 1 when pda_cam is null BEFORE Player_ApplyModeChanges destroys
// the removed PlayerModePda.
void sync_slot1(uint8_t *player, game::Cam *pda_cam);

// Belt-and-braces teardown guard called at PlayerModePda_OnExit (0x006a8c30)
// before CamPda is deleted: clears slot 1 if it still points at this mode's
// CamPda (covers non-SelectViewMode teardowns such as level unload/reattach).
void on_mode_pda_exit(void *mode_pda);

// True when nonzero Graphics.SetBoundaryEffect strength should be clamped to
// 0.0f so the player's VR eyes remain full-color.
bool suppress_boundary_effect();

// Update thread (interaction_game::on_player_update): tracks active transitions
// to tag/untag "Satellite overlay" onto gui_layers::kPda via MrxVrSupport,
// coordinates kPda's wanted bit with pda_handheld, and removes any stale
// consumed Satellite Designator left in hand after a cancel (after a grace
// period so PostEndStep's 0.2 s completion timer is never raced).
void on_frame();

// Update thread (weapons::on_before_attachments, before AttachSys): resolves
// [VrDisplay] on any held Source::kSupport weapon carrying one (standby and
// targeting alike) and writes RuntimePhysicalLink(human, weapon, kPalm[hand],
// attach_local[hand]) so the tablet sits at the tuned HP_VR_Grip pose.
void on_before_attachments();

// Update thread (reimpl/input/pad_masks.cpp, after controls and vr_menu):
// while active() and not in an interactive menu, feeds left-stick panning into
// pad bytes 9..0xc (for PlayerModePda_UpdateControls / CamPda), suppresses
// accidental RT in pad[0x14], and pulses pad[0x14] = 0xff for 1 frame on a
// fresh press of the holding hand's Use button (minigame start & sector hit).
void on_pad_bytes(game::PadState *pad);

// Requests clean cancellation of the active PlayerModePda by setting
// mode_pda + 0x49 = 1 so the next PlayerModePda_Update invokes its Lua cancel
// callback (SatelliteTargettingCancel) and tears down the mode cleanly.
void request_cancel();

}  // namespace mc2vr::satellite_designator
