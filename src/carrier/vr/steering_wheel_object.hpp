// The visible steering wheel (docs/vehicle_first_person.md "Wheel"): a real
// engine object that shows the fitted wheel (vr/steering_wheel) while the
// player drives from a first-person seat. The car's own wheel is static body
// mesh, so this is the wheel the player sees turn.
//
//   - Spawned the engine's own way, as Lua's Junk.SpawnWithModel does: a
//     static, non-physical template (World_SpawnObject), flagged dynamic, its
//     model relation set to the mod package's wheel model of the nearest rim
//     radius (mc2vr_steering_wheel_r14 .. _r26, docs/mod_assets.md). The
//     engine requests and streams the model itself and draws the object like
//     any prop (lit, shadowed, culled).
//   - Attached to the vehicle as Lua's Object.Attach does: a RuntimePhysicalLink
//     record, parent hardpoint = the rider's seat hardpoint, local pose = the
//     rider link's local pose ∘ the wheel's pose in seat space (model +X/+Y/+Z
//     -> the fit's right / up / normal, turned about the normal by the wheel
//     angle). Rewritten every frame with Relation_Set, so the engine's link
//     listener queues the vehicle for this frame's attach pass.
//   - Removed (detached, then Object_DestroyPickup = Object.Remove's path)
//     when the seat is left, the wheel is invalid or the vehicle changes. An
//     object the engine removed itself (world teardown, a load, its parent's
//     removal) is noticed by its handle no longer naming our model, and only
//     forgotten.
#pragma once

namespace mc2vr::steering_wheel_object {

// Update thread, once per player-0 update, after the interaction stage
// (Player_FrameUpdate: the wheel's angle is this frame's; the attach pass
// that composes the link runs later in the same frame).
void on_frame();

// 10 s window report (render_dump's poller; logged by the update thread).
void report_window();

} // namespace mc2vr::steering_wheel_object
