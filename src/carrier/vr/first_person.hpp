// First-person camera (docs/first_person_camera.md). The on-foot camera's update
// (reimpl/camera/cam_human_update.cpp) has a first-person view: rotation from
// the look input and the camera's own tuning, no orbit placement, obstruction
// off. First person is always on (body_preview=orbit is the debug view of the
// orbit camera). This module owns the VR policy it asks for: where the eyes
// are. Head hiding, the head-driven body and room-scale
// placement are later increments.
//
// Eye point = the character's pose position (its feet) + eye height up + a
// small forward offset along the view's horizontal forward (until head hiding,
// it keeps the view in front of the face rather than inside the head mesh).
#pragma once

#include <cstdint>

namespace mc2vr::first_person {

// first_person_eye_height=<metres above the character's pose position> (default 1.65).
bool set_eye_height(const char *value);
// first_person_eye_forward=<metres ahead, along the view's horizontal forward> (default 0.15).
bool set_eye_forward(const char *value);

// The first-person camera's near plane, m: close enough that the player's
// own body (chest, arms, hands, about 10-25 cm from the eyes) isn't clipped.
// The stock 0.2 m cut much of it away.
inline constexpr float kNearPlane = 0.05f;

// The eye point for a character at `character` (its pose position) and the
// view's rotation (view_matrix: 4x4, rows = axes; row 2 = forward) into out.
// Update thread, once per on-foot camera update in first person.
void eye_position(const float character[3], const float *view_matrix, float out[3]);

// The camera whose first-person view ran this frame (CamHuman_Update), and
// whether a camera is it (CamSlot_ComposeSettings: its own near wins).
void on_view_camera(const void *camera);
bool is_view_camera(const void *camera);

// VR: the stock look assist is off in first person (CamHuman_Update hands
// CamHuman_ComputeLookDeltas no lock target). Per first-person frame: whether
// the camera had a lock target the stock code would have assisted toward, and
// the yaw between the view and it, degrees.
void on_look_assist(bool had_target, float yaw_offset_deg);

// 10 s window report (render_dump's poller).
void report_window();

} // namespace mc2vr::first_person
