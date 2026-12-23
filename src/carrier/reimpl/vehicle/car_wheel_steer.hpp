// CarWheel_UpdateSteer (0x0044f6c0) — reimplementation.
//
// STATUS: transcribed (2026-12-23) from the disassembly; not live-verified yet.
// Ghidra plate: CarWheel_UpdateSteer. Notes:
// docs/reverse_engineering/vehicle_steering.md, docs/vehicle_first_person.md.
// Original: ESI = wheel, EDI = action, stack (dt, rigid body, steer in),
// ret 0xc; per physics step for the first steerable wheel of a car
// (CarPhysicsAction_Apply -> FUN_00449e00; the others copy its result).
// Entry: game::CarWheel_UpdateSteer (hooks/reimpl.cpp).
//
// The wheel's frame (unsteered: the chassis' axes; steered: the chassis' x
// axis turned about its up by last step's angle, through a first-order
// quaternion), then the applied angle: from the normalized state, eased
// toward max angle · speed loss · steer in, rate-limited (inertia < 0: with
// the input released or reversed, damped toward 0 first) or damped
// (Math_DampToward with the inertias); then the visual angle eases toward it
// and the normalized state is written back.
//
// VR: for the car whose steer this frame is the held steering wheel's
// (vr/steering_wheel.hpp: the reimplemented car seat controller names the
// vehicle), the applied angle is max angle · speed loss · steer directly:
// the road wheels follow the hands without the rate limit or the damping;
// the speed loss stays (the game's high-speed stability).
//
// Calls (original): Float_Sqrt, FUN_0088ed80, Math_DampToward.
// Writes: the wheel's frame, applied / visual angle and normalized state.
#pragma once

#include <cstdint>

namespace mc2vr::reimpl {

void CarWheel_UpdateSteer(uint8_t *wheel, uint8_t *action, float dt, uint8_t *body, float steer_in);

} // namespace mc2vr::reimpl
