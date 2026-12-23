// The player's body measurements (docs/body_placement.md): what the tracked
// space is mapped onto the character with. Today one value, the standing eye
// height, read by the poser link (the template scale), the tracked body and
// the camera (the playspace scale), and the seat view (the seated baseline:
// docs/vehicle_first_person.md).
#pragma once

namespace mc2vr::player_calibration {

// conf: player_eye_height=<m>, the player's standing eye height as STAGE
// measures it (the eyes' midpoint above the floor; 1.0..2.3; required with
// the poser server).
bool set_eye_height(const char *value);
// The player's standing eye height, m; 0 when not set.
float eye_height();

} // namespace mc2vr::player_calibration
