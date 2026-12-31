// VehicleSeatControllerBoat_Update (0x00698f70) — reimplementation.
//
// STATUS: transcribed (2026-12-31) from the disassembly; not live-verified yet.
// Ghidra plate: VehicleSeatControllerBoat_Update. Notes:
// docs/reverse_engineering/vehicle_steering.md, docs/vehicle_first_person.md.
// Original: thiscall(controller; human, binding, dt, x), ret 0x10; slot +0x0c of
// VehicleSeatControllerBoat_vtbl (the boat seat's ControllerPlayer variant),
// from PlayerModeVehicle_UpdateControls once per frame.
// Entry: game::VehicleSeatControllerBoat_Update (hooks/reimpl.cpp).
//
// Unless the human's controller component suspends it (+0x460): throttle
// (axis 6 or pad override +0x58, suppressed while +0x63), brake (axis 7 or
// pad override +0x59), raw steer (axis 9/10, + = left) and handbrake (LT)
// posted to the boat command queue (FUN_00538de0, last record dword 0). Then,
// for a car camera (class 8), the slot's view position to FUN_0054ecc0, and
// the seat weapon update.
//
// VR: while a hand holds the steering wheel (vr/steering_wheel.hpp), the
// steer is the wheel's (its angle / the lock), and each holding hand's
// trigger adds to the pedals: the right hand's the throttle, the left's the
// brake (the larger of the pad's and the hand's).
//
// Calls (original): PoseStore_HandleToSlot, Input_GetAxis, thunk_Input_IsDown,
// FUN_00538de0 x4, thunk_FUN_0255fb10, CameraTable_FindController, the
// camera's vtable +0x2c, thunk_FUN_02536b20, VehicleSeat_UpdateWeapon.
#pragma once

#include "game/vehicle.hpp"

namespace mc2vr::reimpl {

void VehicleSeatControllerBoat_Update(game::SeatControllerBoat *self, uint32_t human, game::InputBinding *binding,
                                      float dt, uint32_t x);

} // namespace mc2vr::reimpl
