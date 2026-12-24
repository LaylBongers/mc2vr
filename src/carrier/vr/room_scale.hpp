// Room-scale placement (docs/room_scale.md): walking in the room moves the
// character's physics proxy, with collision, and the play space follows it
// (Godot's character-body-centric model).
//
// Per frame, from the reimplemented HumanPhysics_FrameStep
// (reimpl/physics/frame_step.hpp), for the VR player's physics actor:
//   1. on_pre_step: the request. The body target is the HMD minus a neck
//      offset along the head's horizontal forward, relative to the anchor
//      (camera_table::set_anchor), on the floor; the request is its world
//      offset from the character origin, clamped to kMaxSpeed. While the
//      tracked first-person body isn't live the anchor is zero (stock); when
//      it becomes live, after a teleport, or on a recentre, the anchor resets
//      under the head (nothing to request).
//   2. The step runs the request as its own phase (frame_step.cpp) and
//      on_room_moved gets the horizontal motion it achieved; the anchor moves
//      by it carried into LOCAL, so the head stays where it was in the world
//      and the body is under it.
//   3. on_post_step: the gap left (wanted − achieved) fades the view
//      (view_fade, kRoomScale): blocked by a wall, the head is past the body.
// The window report logs the step's facts (stepping, passes, motion against
// velocity) and the room-scale outcome.
#pragma once

#include <cstdint>

#include "vr/vec_math.hpp"

namespace mc2vr::room_scale {

struct Request {
    bool move = false;  // run the phase this frame
    math::Vec3 d;       // world, horizontal: the displacement to integrate
};

// HumanPhysics_FrameStep, update thread. player = the VR player's human
// physics actor (reimpl::player_actor()), null when none.
// After the pre-step (owners set up, no pass run). can_move: the engine side
// allows a room-scale phase for the player this frame (stepped, its owner
// fresh, the engine not moving it itself).
Request on_pre_step(uint8_t *player, float dt, bool can_move);
// The phase finished: the horizontal world motion it achieved.
void on_room_moved(math::Vec3 moved);
// The first-person camera's base turned (CamHuman_Update, via
// full_body::on_view, before the camera position is written): old_rows =
// last frame's base, new_rows = this frame's (4x4, rows = axes). The anchor
// rotates about the HMD so the head stays put in the world and the turn
// pivots at the eyes; the body follows behind the turned view through the
// next phases.
void on_base_turned(const float *old_rows, const float *new_rows);
// After the pass loop (passes = the loop's count), before the post-step frees the owners.
void on_passes(uint8_t *player, int passes);
// After the post-step.
void on_post_step(uint8_t *player);

// 10 s window report (render_dump's poller).
void report_window();

}  // namespace mc2vr::room_scale
