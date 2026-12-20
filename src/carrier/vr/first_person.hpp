// First-person camera (docs/first_person.md). The on-foot camera's update
// (reimpl/camera/cam_human_update.cpp) has a first-person view: rotation from
// the look input and the camera's own tuning, no orbit placement, obstruction
// off. This module owns the VR policy it asks for: whether first person is
// on, and where the eyes are. Head hiding, the head-driven body and room-scale
// placement are later increments.
//
// Eye point = the character's pose position (its feet) + eye height up + a
// small forward offset along the view's horizontal forward (until head hiding,
// it keeps the view in front of the face rather than inside the head mesh).
#pragma once

#include <cstdint>

namespace mc2vr::first_person {

// mc2vr.conf first_person=on|off (default off). False on bad input.
bool set_enabled(const char *value);
// first_person_eye_height=<metres above the character's pose position> (default 1.65).
bool set_eye_height(const char *value);
// first_person_eye_forward=<metres ahead, along the view's horizontal forward> (default 0.15).
bool set_eye_forward(const char *value);

bool enabled();

// The first-person camera's near plane, m: close enough that the player's
// own body (chest, arms, hands, about 10-25 cm from the eyes) isn't clipped.
// The stock 0.2 m cut much of it away.
inline constexpr float kNearPlane = 0.05f;

// The eye point for a character at `character` (its pose position) and the
// view's rotation (view_matrix: 4x4, rows = axes; row 2 = forward) into out.
// Update thread, once per on-foot camera update in first person.
void eye_position(const float character[3], const float *view_matrix, float out[3]);

// TEMPORARY near-plane probe (2026-12-20: the 0.05 m write reaches the render
// only briefly, then the views read 0.3). CamHuman_Update: the camera's near
// before our write and after Cam_Update. camera_table's fill: the slot's
// camera object and its entry's near (last frame's copy).
void note_near(const uint8_t *camera, float before, float after);
void note_entry(uintptr_t slot, uintptr_t entry_rot);

// 10 s window report (render_dump's poller).
void report_window();

} // namespace mc2vr::first_person
