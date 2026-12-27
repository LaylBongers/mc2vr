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
//   - the seat eye: the seat's hips (seat space; the rider's root is the seat
//     frame) plus the reference pose's pelvis -> eyes, i.e. the seated hips
//     with an upright torso: the head and torso of the seat animations
//     (steering, the get-in's lean) don't move it. The hips: data, not the
//     animation: the vehicle model's HP_VR_SeatHips_<seat hardpoint> (the
//     rider link's hardpoint names it; the seat template marked with VrSeat;
//     in the model's override, bootstrapped by fit-seats), resolved
//     at the first seat-view frame. Without it the stock seat hardpoint stands
//     for the hips (an error, logged with the vehicle and seat);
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

// full_body: whether the rider is posed seated (the seat view runs for it
// with a baseline, its seat eye resolved and the HMD in use), and the seated frame: the eye the
// camera renders for the HMD position hp_local (LOCAL), in model space (the
// rider's root is the seat frame), and the facing P (STAGE -> model yaw: the
// recorded torso heading onto the seat's forward; W·P = K·Q with the seat
// view's base K).
bool pose_seated(uint32_t character);
bool seated_frame(math::Vec3 hp_local, math::Vec3 *eye_model, math::Quat *stage_to_model);

// full_body (the controller's OnPose for the tracked character while it's a
// rider): the upright offset the seat eye stands on, model space (the rider's
// root is the seat frame): the reference pose's pelvis -> eyes midpoint (the
// upright torso).
void on_rider_upright(math::Vec3 upright);

// The seat space (the seat frame = the rider's model space) for the
// first-person seat the player sits in, update thread:
//   - the seat view runs (seated in a first-person seat, the seat frame
//     composed within the last 2 frames) and the seat is a driver's;
bool running();
bool driver_seat();
//   - the vehicle and the rider the seat frame was last composed for (while running);
bool seat_objects(uint32_t *vehicle, uint32_t *rider);
//   - a STAGE point (player metres) in seat space, as the seat view maps the
//     tracked space (the camera's and the seated body's mapping);
bool stage_to_seat(math::Vec3 stage, math::Vec3 *seat);
//   - a seat-space point in the world (the last composed seat frame).
bool seat_to_world(math::Vec3 seat, math::Vec3 *world);

// 10 s window report (render_dump's poller).
void report_window();

} // namespace mc2vr::seat_view
