// The visible steering wheel (docs/vehicle_first_person.md "Wheel"): the
// engine-spawned wheel of the car's template, driven while the player drives
// from a first-person seat. The car's own wheel is static body mesh, so this
// is the wheel the player sees turn.
//
//   - Spawned by the engine, not by us: every car template's PhysicalLink row
//     (docs/vehicle_first_person.md "Generated placements") spawns
//     a "MC2VR Steering Wheel r<n>" object at vehicle spawn and links it on
//     the car model's HP_VR_SteeringWheel (F67213DF) with an identity local pose.
//   - Found once per vehicle, by data: its RuntimePhysicalLink child on
//     HP_VR_SteeringWheel whose template has a VrSteeringWheel row
//     (hooks/vr_components.hpp; until the child's model has loaded and its
//     RimHardpoint resolves, no wheel). A vehicle without one has no VR wheel
//     (logged once per vehicle).
//   - Its geometry for vr/steering_wheel (every frame, seat space): the
//     hardpoint's world frame in the seat frame (both Object_GetHardpointWorld-
//     Matrix on the vehicle, the same instant); radius = the control's
//     RimHardpoint distance from its origin in the wheel plane, lock = its
//     LockAngle (both read once when found).
//   - Turned: its link record's local rotation is rewritten every frame with
//     Relation_Set to the wheel's angle about the hardpoint's +Z (the column,
//     toward the driver), the rest of the record as the engine wrote it; the
//     update fires the engine's link listener, so this frame's attach pass
//     composes it. Set back to identity when the driver leaves it.
#pragma once

namespace mc2vr::steering_wheel_object {

// Update thread, once per player-0 update, after the interaction stage
// (Player_FrameUpdate: the wheel's angle is this frame's; the attach pass
// that composes the link runs later in the same frame).
void on_frame();

// 10 s window report (render_dump's poller; logged by the update thread).
void report_window();

} // namespace mc2vr::steering_wheel_object
