// The tracked full body (docs/full_body.md), first slice: in first person
// (always on) with an HMD, the player character takes the pose EgoPoser
// estimates from the trackers (vr/poser_link), retargeted onto the game skeleton
// (vr/body_retarget), with the head and hands pinned to the HMD and the
// grips, and the first-person camera at the posed eyes.
//
// Pieces:
//   - the writer: our bone controller at priority 20 (hooks/body_controller),
//     attached to the on-foot camera's target; on_pose() decides each frame
//     whether to pose and writes the Root subtree's locals;
//   - placement (slice, temporary): the facing yaw P (STAGE -> model, below),
//     the Root over the character origin, the eyes at the HMD's height above
//     the floor;
//   - the camera: on_view() puts the first-person camera base where
//     base + the render-side HMD offset = the posed eye (docs/first_person_camera.md
//     "Camera at the posed eyes").
//
// Facing: P keeps the body consistent with what the HMD shows,
//   W · P = K · Q, W the character's model->world rotation, K the camera
//   base's LOCAL->world rotation (last frame's view, the one the HMD offset
//   rides on), Q the STAGE->LOCAL rotation. The look input turns the view as
//   before, and the body and hands are where the real ones are, as seen from
//   the eyes. In the orbit preview K is the orbit camera's.
//
// When it poses: the HMD in use (in first person, always on, or the orbit
// preview), and the on-foot camera following the character (vehicles, ragdoll and script
// cameras aren't on foot: the controller sits idle and the game's own pose
// shows). Seated in a first-person seat (vr/seat_view.hpp pose_seated) it
// poses the upper body: the pelvis and legs stay the seat animation's, the
// facing and the eye target are the seat view's (body_retarget::Inputs::Seated).
// A rider entering, getting out or in an enclosed seat isn't posed. In those conditions the tracked body is required: a frame it can't
// pose (no body from the poser server, a stale body, no HMD pose, a skeleton
// that isn't the mapped one, an undecodable pose) is an error, logged as
// "body: ERROR" / "body: FATAL" and counted in the 10 s line.
#pragma once

#include <cstdint>

#include "game/camera.hpp"
#include "hooks/body_controller.hpp"
#include "vr/tracking.hpp"
#include "vr/vec_math.hpp"

namespace mc2vr::full_body {

// body_preview=off|orbit (default off): keep the stock orbit camera while the
// body is posed from the trackers, to watch it from outside.
bool set_preview(const char *value);
// The orbit preview is on (CamHuman_Update keeps the orbit view).
bool preview();

// CamHuman_Update, update thread, every update: the camera's target and
// whether it has the on-foot physics actor. Attaches the writer.
void on_camera_target(uint32_t handle, bool on_foot);

// CamHuman_Update, after the view's rotation (both views): mtx is the camera
// matrix (rows = axes, translation at [12..14]). Records the base for the
// next frame's facing. In the first-person view, if the body was posed this
// frame, writes the camera position so the rendered eye is the posed eye and
// returns true; false = not posed (no HMD, or an error already logged).
bool on_view(const game::Pose &character, float *mtx, bool first_person_view);

// The character whose body (and hands) follow the trackers this frame: the
// on-foot camera target with the pose writer attached, in HMD mode; 0 when
// none. Update thread, after CamHuman_Update.
uint32_t tracked_character();

// The HMD's world offset from the tracked character's origin as the
// first-person view renders it: this frame's HMD (camera_table::frame_union),
// relative to the room-scale anchor, along last frame's camera base (the
// fill's offset, union_offset). Valid while tracked_character() is; update
// thread, any phase of the frame.
bool head_offset(math::Vec3 *world);
// That camera base: last frame's first-person camera matrix (4x4, rows =
// axes), the K the body is posed against this frame. Null unless
// tracked_character().
const float *base_rows();

// The character posed seated (a first-person vehicle seat: its upper body
// follows the trackers), 0 when none. Not tracked_character(): the on-foot
// users of that (the weapons) don't apply to a rider.
uint32_t seated_character();
// The tracked frame the body was last posed from (update thread): the
// STAGE poses it used and how STAGE maps onto the world, for code that
// tests the real hands against the real body (vr/weapons' slot zones).
struct StageFrame {
    uint64_t frame = 0;          // hooks::frame_count() it was posed on
    math::Quat stage_to_world;   // W · P: a STAGE direction -> world
    float scale = 1.0f;          // the playspace scale k (character metres per player metre)
    tracking::Pose head;         // STAGE, the HMD the camera renders
    tracking::Pose grip[2];      // STAGE, located for the head's display time (flags as located)
};
// The last posed frame if it was this update's or the previous one; false
// otherwise (not posed: no HMD, not on foot, an error).
bool stage_frame(StageFrame *out);

// The controller's OnPose (hooks/body_controller.cpp), update thread.
void on_pose(uint32_t handle, hooks::body_controller::PoseView &pose);
void on_pose_undecodable(uint32_t handle);

// 10 s window report (render_dump's poller).
void report_window();

} // namespace mc2vr::full_body
