// The alignment check (docs/body_placement.md "Alignment check"): measures,
// read-only, whether the rendered view and the posed body agree, end to end,
// and attributes a disagreement to the frames the two paths go through.
//
// The camera path places the view from the HMD in LOCAL through the camera
// base (camera_table); the body path poses the hands from the controllers in
// STAGE through the facing P (full_body, body_retarget). Each standing posed
// frame:
//   - on_solved (OnPose, after the solve): the solve's inputs and result and
//     the attribution measured right there: LOCAL's tilt against STAGE, the
//     HMD carried LOCAL -> STAGE against the head located in STAGE, the
//     character's tilt, and the facing residual conj(K)·W·P·conj(Q) (identity
//     when K·Q is a yaw, which P keeps);
//   - on_view (CamHuman_Update, the first-person view, after its base is
//     written): the camera-time character pose and base rows;
//   - the frame's slot-0 fill (camera_table::last_player_fill) gives the
//     rendered view.
// The next on_solved evaluates the completed frame: the rendered eye against
// the posed eye, the rendered view rotation against the body's (W·P·head),
// and each controller's wrist as seen from the real head against the posed
// hand bone as seen from the rendered view; plus the base rows before the
// compose against the base the body used, and how far the character moved
// and turned between the solve and the camera (room-scale's phase and the
// engine run in between).
//
// Update thread. 10 s line `body: align` (from full_body::report_window).
#pragma once

#include <cstdint>

#include "vr/vec_math.hpp"

namespace mc2vr::body_align {

struct Solved {
    uint64_t frame = 0;
    math::Quat wq;        // W, the character's model -> world rotation at the solve
    math::Vec3 wt;        // its position
    math::Quat P;         // the facing (STAGE -> model)
    math::Quat q_ls;      // Q, STAGE -> LOCAL (tracking_in_local)
    math::Quat K;         // the camera base's LOCAL -> world rotation the facing used
    float k = 1.0f;       // the playspace scale
    math::Vec3 eye_model; // the camera's eye target, model space
    // The HMD from the camera's union pose carried into STAGE, and the head
    // located directly in STAGE for the same display time.
    math::Vec3 head_union_pos, head_loc_pos;
    math::Quat head_union_rot, head_loc_rot;
    // Per hand: checked this frame (the grip tracked and fully weighted, IK
    // run, no two-handed grip or held control moving it off the controller),
    // the posed hand bone (model) and the controller's wrist relative to the
    // located head in its frame (OpenXR view axes), times k.
    bool hand_ok[2] = {};
    math::Vec3 hand_model[2];
    math::Vec3 hand_expect[2];
};

void on_solved(const Solved &s);
// rows = the base's 4x4 (rows = axes); its rotation is what the fill reads.
void on_view(uint64_t frame, math::Vec3 char_pos, math::Quat char_rot, const float *rows);
void report_window();

}  // namespace mc2vr::body_align
