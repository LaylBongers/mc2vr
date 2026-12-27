// The steering wheel the VR driver's hands hold (docs/vehicle_first_person.md
// "Wheel"). A car's own wheel is static body-mesh geometry the game never turns
// (docs/reverse_engineering/vehicle_steering.md); the wheel held here is the
// engine-spawned one of the car's template (vr/steering_wheel_object finds it
// and turns it), so this is its game-side model: where it is, its angle, and
// what the hands on it do.
//
//   - Where (seat space = the rider's model space): the vehicle's
//     HP_VR_SteeringWheel, its radius and lock from the control's
//     VrSteeringWheel (RimHardpoint, LockAngle), set every frame by
//     vr/steering_wheel_object while a first-person driver's vehicle has one
//     (a bike's handlebars behave as a wheel for now).
//   - The interaction provider (serves seats): the rim is one grab region;
//     each hand's candidate is the nearest rim point within reach. A grab
//     holds the wheel at that angle on the rim.
//   - The angle: the held hands' turn about the column since they took hold
//     (both: their mean), rebased whenever a hand takes or lets go; clamped
//     to ±LockAngle. With no hand on it the wheel returns to centre.
//   - Pedals: the right hand's trigger is the throttle, the left's the brake /
//     reverse, each only while that hand holds the wheel.
//   - The body: each holding hand's palm is pinned to its point on the turned
//     rim (body_retarget::Inputs::hand_pin), keeping the tracked rotation.
//   - The engine: the reimplemented car seat controller takes the steer and
//     pedals while the wheel is held (reimpl/vehicle/seat_controller_car.hpp).
#pragma once

#include <cstdint>

#include "vr/interaction.hpp"
#include "vr/vec_math.hpp"

namespace mc2vr::steering_wheel {

// seat_view, at the seat cut and when the seat is left: the hands and the
// angle start afresh.
void on_seat_taken();
void on_seat_left();

// The wheel in seat space: the hardpoint's origin and axes (model +X/+Y/+Z =
// right / up / normal), the rim radius and the turn to full lock.
struct Geometry {
    math::Vec3 centre;
    math::Vec3 right, up, normal;  // the wheel plane's axes; normal toward the driver
    float radius = 0.0f;
    float lock = 0.0f;  // radians each way (VrSteeringWheel.LockAngle)
};
// vr/steering_wheel_object, every frame while seated (after the interaction
// stage): the seat's wheel, or nullptr = none (the hands let go).
void set_geometry(const Geometry *geo);
// The wheel's turn, radians (+ = counter-clockwise as the driver sees it = left).
float angle();

// The reimplemented car seat controller (update thread, the controls pass):
// whether a hand holds the wheel, the steer (+ = left, -1..1) and the pedals
// of the holding hands (0..1).
struct Drive {
    bool held = false;
    float steer = 0.0f;
    float throttle = 0.0f;
    float brake = 0.0f;
};
Drive drive();

// The car seat controller, when it posts the held wheel's steer for a vehicle;
// and the car physics (CarWheel_UpdateSteer, each step): whether a car
// (its physics component's owner handle) steers directly by the wheel.
void on_steer_posted(uint32_t vehicle);
bool direct_for(uint32_t vehicle);

// The seated body (full_body, OnPose): where a holding hand's palm goes, seat
// space; false when that hand doesn't hold the wheel.
bool hand_pin(int side, math::Vec3 *palm);

// The interaction provider (vr/interaction_game's list).
interaction::Provider &interaction_provider();

// 10 s window report (render_dump's poller).
void report_window();

} // namespace mc2vr::steering_wheel
