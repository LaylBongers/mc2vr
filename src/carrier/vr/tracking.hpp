// Head and controller tracking on a fixed 60 Hz clock (docs/xr_session.md
// "Tracking"), the input of the full-body pose (docs/full_body.md,
// docs/egoposer.md).
//
// OpenXR side (owned here, on the game's session):
//   - an action set with a grip and an aim pose action and the semantic
//     input actions (Action) for both hands, bound for Valve Index, Oculus
//     Touch, HTC Vive and khr/simple_controller;
//   - a STAGE reference space (floor origin) for sampling, else LOCAL with
//     its origin moved down by a fixed height. Rendering keeps xr_session's
//     LOCAL space; nothing here touches the views.
//
// Sampling: every OpenXR frame the frame thread syncs the actions and locates
// the head (VIEW space) and the four action spaces at the frame's predicted
// display time. Those per-frame poses are resampled onto the 60 Hz grid
// (XrTime n * 1e9 / 60, integer math): positions lerped, orientations slerped
// between the two frames that bracket each grid time. Locating at past grid
// times directly is not relied on (runtimes don't promise a pose history).
//
// Per-frame hand-off: the poses located for each frame (at its predicted
// display time, before resampling) go into a second, short ring, so the body
// can take its hand targets at the display time its camera renders
// (located_at).
//
// Hand-off: the samples go into a ring (kRingSize) behind a sequence counter:
// the frame thread is the only writer and never waits; any number of readers
// (update thread, the report) copy the latest N without locking and retry if
// the writer lapped them. The data stays raw STAGE-space OpenXR (+X right,
// +Y up, -Z forward, metres); conversion to the model's conventions is the
// feature builder's job.
#pragma once

#include <cstdint>

#include "vr/vec_math.hpp"
#include "vr/xr_api.hpp"

namespace mc2vr::tracking {

// Per-pose flags: the XrSpaceLocationFlags bits of the location.
inline constexpr uint32_t kOrientValid = XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
inline constexpr uint32_t kPosValid = XR_SPACE_LOCATION_POSITION_VALID_BIT;
inline constexpr uint32_t kOrientTracked = XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT;
inline constexpr uint32_t kPosTracked = XR_SPACE_LOCATION_POSITION_TRACKED_BIT;
inline constexpr uint32_t kValid = kOrientValid | kPosValid;
inline constexpr uint32_t kTracked = kOrientTracked | kPosTracked;

// One tracked pose in the tracking space (STAGE, or the LOCAL fallback).
// Interpolated samples: valid bits = either bracketing frame had it (the
// valid one is used when only one did), tracked bits = both frames had it.
struct Pose {
    math::Vec3 pos;
    math::Quat rot;
    uint32_t flags = 0;
};

enum PoseId : uint32_t { kHead, kGripLeft, kGripRight, kAimLeft, kAimRight, kPoseCount };

// Sample flags.
inline constexpr uint32_t kSampleGap = 1;  // a discontinuity precedes this sample (start, stall > 250 ms,
                                           // tracking-space change): don't difference across it

// 60 Hz grid: sample n is at XrTime n * kGridNum / kGridDen ns (exact integers).
inline constexpr int64_t kGridNum = 50000000, kGridDen = 3;
inline constexpr int64_t grid_time(int64_t n) { return n * kGridNum / kGridDen; }

struct Sample {
    int64_t time = 0;   // XrTime of the grid point, ns
    int64_t grid = 0;   // its grid index (consecutive between gaps)
    uint32_t flags = 0; // kSampleGap
    Pose pose[kPoseCount];
};

inline constexpr uint32_t kRingSize = 128;  // EgoPoser's 80-frame window + margin
inline constexpr uint32_t kMaxRead = 96;     // most samples one read_latest copies

// Any thread, never blocks the writer: copies the latest min(n, kMaxRead,
// available) samples into out, oldest first; returns how many.
uint32_t read_latest(Sample *out, uint32_t n);

// One OpenXR frame's located poses: the head and the action spaces at the
// frame's predicted display time, raw (flags as located; 0 for a hand whose
// actions were inactive).
struct Located {
    int64_t time = 0;  // the frame's predicted display time (XrTime, ns)
    Pose pose[kPoseCount];
};

inline constexpr uint32_t kLocatedRing = 32;  // slots; the newest 31 frames are readable (about 0.34 s at 90 Hz)

// Any thread: the poses located for the frame whose predicted display time is
// `display_time` (xr_session::ViewState::display_time, the camera's head
// pose). The frame thread locates them before it offers that frame to the
// render thread, so they're published before anyone sees the frame's views;
// never waits. False when that frame isn't in the ring (never located, or
// older than kLocatedRing frames).
bool located_at(int64_t display_time, Located *out);

// Any thread: the most recently published located frame (no wait). False before
// the first frame is located.
bool latest_located(Located *out);

// Any thread: the tracking space's pose in the session's LOCAL space (the
// render space, docs/camera.md), located every frame at its display time:
// p_local = rot · p_tracking + pos. False if not located in the last second.
// STAGE and LOCAL are both gravity-aligned, so rot is a yaw.
bool tracking_in_local(Pose *out);

// Samples produced so far (any thread).
uint64_t produced();

// The semantic input actions (docs/input_injection.md "Source: OpenXR actions"): what the player
// means, not which button. Each is a float input per hand; the bindings to
// each controller's inputs are suggested here and rebound in the runtime.
//   - kGrab: grab / hold (the squeeze: Index's hand closing on the
//     controller, Touch's grip trigger, Vive's grip click; none on the
//     simple controller);
//   - kFire: fire / use what the hand holds (the trigger; select on the
//     simple controller);
//   - kPrimary: the hand's primary face button (Touch: right A, left X;
//     Index: A; Vive: the menu button; none on the simple controller): the
//     game's context action (vr/controls "use"), and the cycle of a body
//     slot's item held in that hand (the interaction system's claim).
enum class Action : uint32_t { kGrab, kFire, kPrimary, kCount };

// Any thread: the hand's (0 left, 1 right) action value, 0..1, as of the
// latest begun frame; 0 while the action is inactive (no input focus, no
// controller, no binding).
float action(Action a, int hand);

// The game commands: hand-agnostic (the runtime may bind them to either
// hand), for game controls that aren't a hand's interaction
// (docs/input_injection.md):
//   - kMove: two-axis, x right, y forward (the left thumbstick; Vive: its
//     trackpad);
//   - kTurn: two-axis, x right (the right thumbstick; Vive: its trackpad);
//     snap turn reads x;
//   - kSprint: run; a click latches it, as the game's own L3 does, until
//     stopping or raising the weapon; x = 0..1 (the left stick click; Vive:
//     the left trackpad click);
//   - kMenu: left controller B (Touch: left Y; Vive: right trackpad click):
//     outside a menu, short press opens PDA and long press opens Pause; inside
//     a menu, press backs out / exits.
enum class Command : uint32_t { kMove, kTurn, kSprint, kMenu, kCount };
struct Vec2 {
    float x = 0.0f, y = 0.0f;
};

// Any thread: the command's value as of the latest begun frame (a one-axis
// command in x); 0 while inactive.
Vec2 command(Command c);

// ---- session hooks (xr_session.cpp) ------------------------------------------------------

// Render thread, session setup, before the frame thread starts: creates the
// action set, suggests bindings, attaches it (once per session), creates the
// action spaces, the VIEW space and the STAGE tracking space. Failure is fatal
// (log.hpp); the return value is always true.
bool on_session_created(PFN_xrGetInstanceProcAddr gipa, XrInstance instance, XrSession session);

// Frame thread, once per begun frame (the session is running): xrSyncActions,
// locate everything at `display_time`, resample onto the 60 Hz grid.
void on_frame_begun(XrTime display_time);

// Frame thread, XR_TYPE_EVENT_DATA_INTERACTION_PROFILE_CHANGED.
void on_interaction_profile_changed();

// Frame thread, XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING.
void on_reference_space_change(XrReferenceSpaceType type);

// Render thread, session teardown (the frame thread is gone).
void on_session_end();

// 10 s window report (render_dump's poller).
void report_window();

} // namespace mc2vr::tracking
