// CamCar_Update (0x00717ba0) — reimplementation.
//
// STATUS: transcribed (2026-12-23) from the disassembly; not live-verified yet.
// Ghidra plates: CamCar_Update, CamCar_UpdateInCarView. Notes:
// docs/vehicle_first_person.md, docs/reverse_engineering/camera_classes.md#camcar.
// Original: thiscall(camera, dt), ret 4; CamCar_vtbl slot 4, once per game
// frame for the car / boat / bike camera (update thread, CameraTable_FillLoop).
// Entry: game::CamCar_Update (hooks/reimpl.cpp).
//
// A view toggle (the request +0x618 flips the view mode +0x61c and resets the
// camera), then the in-car view (mode 1: obstruction off, the switch blend
// cancelled, CamCar_UpdateInCarView, transcribed here) or the orbit
// (obstruction on, CamCar_UpdateOrbitView, original); then Cam_Update.
//
// VR: for a first-person seat (seat_view::active_for: seated, the seat not
// bIsRiderInvisible, first person on) the seat view replaces both: the toggle
// request and the look-back are consumed without effect, the switch blend is
// cancelled and obstruction is off as the in-car view does, the near plane is
// the first-person one, and the working pose is seat_view::seat_camera's
// (the seat hardpoint, the seated eye, the HMD baseline). Without a seat frame
// it falls back to the stock views.
//
// Calls (original): CamCar_Reset, CamCar_UpdateOrbitView, Cam_Update; the in-car
// view: PoseStore_GetPoseByHandle, Matrix_Copy3x4, D3DX (quaternion
// normalize, rotation quaternion/X/Y, multiply, transform normal),
// FUN_00823400 x2, Pose_Compose.
// Writes: the camera object.
//
// Deviations: the in-car view's composed pose starts with serial 0 (the
// original's stack buffer is uninitialised, so its serial could jump by an
// arbitrary amount; here it's the old serial + 1).
#pragma once

#include "game/camera.hpp"

namespace mc2vr::reimpl {

void CamCar_Update(game::CamCar *self, float dt);

} // namespace mc2vr::reimpl
