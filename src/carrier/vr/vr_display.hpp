// Shared [VrDisplay] diegetic screen plumbing for handheld VR display props
// (e.g. MC2VR PDA, Satellite Designator): resolves [VrDisplay] + GripHardpoint
// / ScreenHardpoint into left- and right-hand palm attach poses, computes
// zero-lag world-space screen quads from the freshly posed palm hardpoint, and
// maps them into OpenXR STAGE space for vr/ui_pointer.
//
// Left / right palm symmetry (verified on pmc_hum_mattias.model HIER):
//   kLeftPalm (FA761573, bone 61) and kRightPalm (F450ED0D, bone 83) are exact
//   sagittal mirrors in character model space: R_right = S · R_left · S with
//   S = diag(-1, 1, 1) (0.0000 deg residual; also preserved live by
//   vr/body_retarget).
//   GripHardpoint is authored for the left palm (e.g. left edge of the tablet,
//   offset.x < 0, screen facing the viewer upright: +X right, +Y up, +Z front).
//   - Left hand  (0, kLeftPalm):  attach_local[0] = inverse(GripHardpoint).
//   - Right hand (1, kRightPalm): attach_local[1] = S · attach_local[0] · S,
//     i.e. pos = (-x, y, z) and quat = (x, -y, -z, w).
//   Holding the tablet in the mirrored right-hand pose grips the mirrored right
//   edge (+offset.x) and keeps the screen upright facing the viewer (+X viewer
//   right, +Y up, +Z toward eyes).
#pragma once

#include <cstdint>

#include "game/camera.hpp"
#include "hooks/vr_components.hpp"
#include "vr/full_body.hpp"
#include "vr/vec_math.hpp"

namespace mc2vr::vr_display {

// WORLD-space pose of a [VrDisplay] screen quad. `forward` is the screen's
// front normal (+Z of ScreenHardpoint, pointing toward the viewer).
struct ScreenPose {
    math::Vec3 center{};
    math::Vec3 right{1, 0, 0};
    math::Vec3 up{0, 1, 0};
    math::Vec3 forward{0, 0, 1};
    float half_w = 0.0f;
    float half_h = 0.0f;
    bool valid = false;
};

// Cached hardpoint & [VrDisplay] state resolved from a live spawned object.
struct Resolved {
    vr_components::VrDisplay comp{};
    bool valid = false;
    game::Pose attach_local[2]{};  // [0] = left hand (kLeftPalm), [1] = right hand (kRightPalm)
    math::Vec3 screen_pos{};
    math::Quat screen_q{};
    float half_w = 0.0f;
    float half_h = 0.0f;
};

// Extracts an orthonormal right-handed rigid frame (position + unit quaternion)
// from a 4x4 row-vector engine matrix (rows 0/1 = X/Y axes, row 3 = translation).
bool extract_rigid_frame(const float m[16], math::Vec3 *out_pos, math::Quat *out_q);

// Looks up [VrDisplay] on `handle` (instance or template), verifies its pose
// record is live (PoseStore_GetOwnerObject != nullptr), reads GripHardpoint and
// ScreenHardpoint via Object_GetHardpointLocalMatrix, and populates `out` with
// attach_local[0] (left palm) and attach_local[1] (sagittal-mirrored right palm)
// plus cached screen-local pose and half-extents.
// If `reason` is non-null, sets `*reason = nullptr` when merely waiting for the
// pose record to come live, or a static diagnostic string on a hard error.
bool resolve(uint32_t handle, Resolved *out, const char **reason = nullptr);

// Computes the exact world-space screen pose for a [VrDisplay] held in `hand`
// (0 = left, 1 = right): palm_world x r.attach_local[hand] x screen_local,
// reading body_slot::kPalm[hand] via Object_GetHardpointWorldMatrix.
bool world_screen_pose(uint32_t human, int hand, const Resolved &r, ScreenPose *out);

// Maps `world_sp` into OpenXR STAGE space via `sf` (eye_world <-> head.pos,
// conj(stage_to_world), 1 / scale) and registers it with vr/ui_pointer.
bool register_pointer_surface(uint32_t surface_id, const ScreenPose &world_sp, const full_body::StageFrame &sf,
                              uint8_t hand_mask);

}  // namespace mc2vr::vr_display
