// The steering wheel the VR driver's hands hold (docs/vehicle_first_person.md
// "Wheel"). A car's wheel is static body-mesh geometry the game never turns
// (docs/reverse_engineering/vehicle_steering.md), so this is the wheel's
// game-side model: where it is, its angle, and what the hands on it do.
//
//   - Where (per seat, seat space = the rider's model space): fitted once the
//     driver's hands have settled after the seat cut (both palms within
//     kStillM per frame for kStillFrames frames; at most kFitTimeoutS),
//     from their centre steer pose (the animators put both palms on the rim): centre = their midpoint, radius =
//     half their distance, the column axis back toward the driver raised by
//     wheel_tilt_deg, square to the line between the palms. Driver seats of first-person car seats only;
//     not bikes (their handlebar is a node of its own: later).
//   - The interaction provider (serves seats): the rim is one grab region;
//     each hand's candidate is the nearest rim point within reach. A grab
//     holds the wheel at that angle on the rim.
//   - The angle: the held hands' turn about the column since they took hold
//     (both: their mean), rebased whenever a hand takes or lets go; clamped
//     to ±wheel_lock_deg. With no hand on it the wheel returns to centre.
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

// conf wheel_lock_deg=<degrees the wheel turns each way to full lock> (default 90).
bool set_lock(const char *value);
// conf wheel_tilt_deg=<the column's angle above horizontal, toward the driver> (default 25).
bool set_tilt(const char *value);

// seat_view, at the seat cut: whether the seat gets a wheel (a first-person
// driver seat) and the seat mode it belongs to; then every frame while seated
// the driver's animated palms (left, right) and chest in seat space (the fit
// waits for them to settle: the get-in's tail is upper-body only, so the
// hands are still on their way to the rim at the cut). And when the seat is left.
void on_seat_taken(bool driver, const void *seat_mode);
void on_rider_pose(const math::Vec3 palm[2], math::Vec3 chest);
void on_seat_left();

// The wheel in seat space, valid while the seat has one.
struct Geometry {
    math::Vec3 centre;
    math::Vec3 right, up, normal;  // the wheel plane's axes; normal toward the driver
    float radius = 0.0f;
};
bool geometry(Geometry *out);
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
