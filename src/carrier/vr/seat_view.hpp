// The first-person seat view and its transitions (docs/vehicle_first_person.md).
//
// Situation: the local player's base mode (OnFoot / VehicleEnter / Vehicle,
// docs/reverse_engineering/player_modes.md) and its rider's seat
// (Rider_GetSeat), polled once per frame on the update thread, after the
// player update has applied its mode changes (from the camera updates, or the
// camera-table fill when no camera of ours runs).
//
// Transition (vehicle_transition=freeze, the only one so far):
//   - entering (VehicleEnter): the camera base is frozen at the last one
//     shown (the camera-table fill replaces the base; the HMD still rides on
//     it), so the stock enter animation plays without moving the view;
//   - the seat moment (a new PlayerModeVehicle: Vehicle_AttachToSeat ran, the
//     get-in finished; also a seat change and an immediate enter): fade to
//     black, take the seat (eye, baseline), cut, fade in;
//   - exit start (the base mode returns to OnFoot, the rider still seated):
//     frozen, fade to black; once the rider has no seat, cut to the on-foot
//     view and fade in. Bail-outs and immediate exits do both in one frame.
//   - the hijack QTE's script camera is never frozen (it's the minigame).
//
// The seat view (CamCar, first-person seats: not bIsRiderInvisible):
//   - the seat frame: the vehicle's seat hardpoint the rider is linked to
//     (Object_GetHardpointWorldMatrix of the RuntimePhysicalLink record's
//     hash, times the link's local pose), composed at camera time since the
//     engine's attach pass runs after the camera;
//   - the seat eye: the seated pose's pelvis (model space; the rider's root is
//     the seat frame) plus the reference pose's pelvis -> eyes, i.e. the
//     seated hips with an upright torso: the head and torso of the seat
//     animations (steering, the get-in's lean) don't move it. Taken at the
//     cut, once the pelvis has settled;
//   - the baseline: at the cut, the player's horizontal STAGE position and
//     torso yaw (EgoPoser's chest, else the HMD's heading); height = the
//     calibrated standing eye height (player_eye_height). Rendered eye =
//     seat eye + the head's offset from that standing point, mapped so the
//     recorded torso heading faces the seat's forward. Kept in STAGE, so a
//     runtime recentre of LOCAL doesn't move it.
#pragma once

#include <cstdint>

#include "game/camera.hpp"
#include "vr/vec_math.hpp"

namespace mc2vr::seat_view {

// Update thread, any number of times per frame (the first call polls).
void poll();

// The camera-table fill, for the active slot, before the HMD compose: rows =
// entry+0x10 (3x3 rows, position at +0x30), camera_vtbl = the slot camera's
// vtable. Records the base, or replaces it while frozen.
void on_entry_base(float *rows, uintptr_t camera_vtbl);

// CamCar_Update: whether this car camera shows the first-person seat view.
bool active_for(const game::CamCar *camera);
// The seat view's camera matrix (4x4, rows = axes, translation [12..14]) for
// the rider in vehicle. False = no seat frame (the caller falls back to stock).
bool seat_camera(uint32_t vehicle, uint32_t rider, float *mtx);

// full_body (the controller's OnPose for the tracked character while it's a
// rider), model space: the animated pelvis, the animated eyes' midpoint, and
// the reference pose's pelvis -> eyes midpoint (the upright torso).
void on_rider_pose(uint32_t character, math::Vec3 pelvis, math::Vec3 eyes, math::Vec3 upright_pelvis_to_eyes);

// 10 s window report (render_dump's poller).
void report_window();

} // namespace mc2vr::seat_view
