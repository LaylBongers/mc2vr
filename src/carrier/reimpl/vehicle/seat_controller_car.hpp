// VehicleSeatControllerCar_Update (0x00698810) — reimplementation.
//
// STATUS: transcribed (2026-12-23) from the disassembly; not live-verified yet.
// Ghidra plate: VehicleSeatControllerCar_Update. Notes:
// docs/reverse_engineering/vehicle_steering.md, docs/vehicle_first_person.md.
// Original: thiscall(controller; human, binding, dt, x), ret 0x10; slot +0x0c of
// VehicleSeatControllerCar_vtbl (the car / bike seat's ControllerPlayer
// variant), from PlayerModeVehicle_UpdateControls once per frame.
// Entry: game::VehicleSeatControllerCar_Update (hooks/reimpl.cpp).
//
// Unless the human's controller component suspends it (+0x460): the right
// stick as camera-look events to the human; the throttle (axis 6 or the
// override byte, capped at 0.1 while +0x30), brake (axis 7), handbrake (LT)
// and steer (the left stick's x, the circular gate squared, ± the override
// bytes) and vertical (its y, the same gate) as vehicle commands; the
// throttle − brake event to the vehicle. Then, for a car camera, the slot's
// view position to FUN_0054ecc0, and the seat weapon update.
//
// VR: while a hand holds the steering wheel (vr/steering_wheel.hpp), the
// steer is the wheel's (its angle / the lock), and each holding hand's
// trigger adds to the pedals: the right hand's the throttle, the left's the
// brake (the larger of the pad's and the hand's).
//
// Calls (original): PoseStore_HandleToSlot, Input_GetAxis, thunk_Input_IsDown,
// Float_Sqrt, __libm_sse2_atan2, VehicleCmdQueue_Post x5, thunk_FUN_02533190
// x3 (event post), thunk_FUN_0255fb10, CameraTable_FindController, the
// camera's vtable +0x2c, thunk_FUN_02536b20, VehicleSeat_UpdateWeapon.
//
// Deviations: atan2 is the C runtime's instead of __libm_sse2_atan2 (double
// in and out, rounded to float after).
#pragma once

#include "game/vehicle.hpp"

namespace mc2vr::reimpl {

void VehicleSeatControllerCar_Update(game::SeatControllerCar *self, uint32_t human, game::InputBinding *binding,
                                     float dt, uint32_t x);

} // namespace mc2vr::reimpl
