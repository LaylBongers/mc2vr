// Shared [VrDisplay] diegetic screen plumbing — see vr_display.hpp.

#include "vr/vr_display.hpp"

#include <type_traits>

#include "game/weapons.hpp"
#include "vr/body_slot.hpp"
#include "vr/hud.hpp"
#include "vr/ui_pointer.hpp"

namespace mc2vr::vr_display {

static_assert(std::is_trivially_copyable_v<ScreenPose>);

bool extract_rigid_frame(const float m[16], math::Vec3 *out_pos, math::Quat *out_q)
{
    math::Vec3 x = math::load3(&m[0]);
    math::Vec3 y = math::load3(&m[4]);
    if (!math::normalize(x, &x, 1e-4f)) return false;
    if (!math::normalize(math::reject(y, x), &y, 1e-4f)) return false;
    const math::Vec3 z = math::cross(x, y);
    *out_pos = math::load3(&m[12]);
    *out_q = math::normalized(math::quat_from_basis(x, y, z));
    return true;
}

bool resolve(uint32_t handle, Resolved *out, const char **reason)
{
    if (reason != nullptr) *reason = nullptr;
    if (out == nullptr) return false;
    *out = Resolved{};
    if (handle == 0) return false;

    const auto *display = hooks::vr_components::find<vr_components::VrDisplay>(handle);
    if (display == nullptr) {
        if (reason != nullptr) *reason = "no VrDisplay component";
        return false;
    }
    if (!(display->screen_width > 0.0f && display->screen_height > 0.0f)) {
        if (reason != nullptr) *reason = "invalid VrDisplay screen size";
        return false;
    }

    // Pose record first: Object_GetHardpointLocalMatrix resolves against it.
    if (game::PoseStore_GetOwnerObject(handle) == nullptr) return false;

    alignas(16) float grip_m[16];
    alignas(16) float screen_m[16];
    const bool grip_ok =
        display->grip_hardpoint != 0 && game::Object_GetHardpointLocalMatrix(display->grip_hardpoint, handle, grip_m) != 0;
    const bool screen_ok = display->screen_hardpoint != 0 &&
                           game::Object_GetHardpointLocalMatrix(display->screen_hardpoint, handle, screen_m) != 0;
    if (!grip_ok || !screen_ok) {
        if (reason != nullptr) *reason = "missing GripHardpoint or ScreenHardpoint";
        return false;
    }

    math::Vec3 gt{};
    math::Quat gq{};
    math::Vec3 st{};
    math::Quat sq{};
    if (!extract_rigid_frame(grip_m, &gt, &gq) || !extract_rigid_frame(screen_m, &st, &sq)) {
        if (reason != nullptr) *reason = "degenerate hardpoint matrix";
        return false;
    }

    // Left hand (kLeftPalm, FA761573): attach_local[0] = inverse(GripHardpoint).
    const math::Quat aq_l = math::conj(gq);
    const math::Vec3 ap_l = -math::rotate(aq_l, gt);

    // Right hand (kRightPalm, F450ED0D): sagittal mirror S * attach_local[0] * S
    // with S = diag(-1, 1, 1). Mirrors the grip across the tablet's YZ plane
    // (left edge -> right edge) while keeping the screen upright toward the eyes.
    const math::Quat aq_r = {aq_l.x, -aq_l.y, -aq_l.z, aq_l.w};
    const math::Vec3 ap_r = {-ap_l.x, ap_l.y, ap_l.z};

    game::Pose_SetIdentity(&out->attach_local[0], 0);
    math::store3(out->attach_local[0].pos, ap_l);
    out->attach_local[0].quat[0] = aq_l.x;
    out->attach_local[0].quat[1] = aq_l.y;
    out->attach_local[0].quat[2] = aq_l.z;
    out->attach_local[0].quat[3] = aq_l.w;

    game::Pose_SetIdentity(&out->attach_local[1], 0);
    math::store3(out->attach_local[1].pos, ap_r);
    out->attach_local[1].quat[0] = aq_r.x;
    out->attach_local[1].quat[1] = aq_r.y;
    out->attach_local[1].quat[2] = aq_r.z;
    out->attach_local[1].quat[3] = aq_r.w;

    out->comp = *display;
    out->screen_pos = st;
    out->screen_q = sq;
    out->half_w = display->screen_width * 0.5f;
    out->half_h = display->screen_height * 0.5f;
    out->valid = true;
    return true;
}

bool world_screen_pose(uint32_t human, int hand, const Resolved &r, ScreenPose *out)
{
    if (out == nullptr) return false;
    *out = ScreenPose{};
    if (!r.valid || human == 0 || (hand != 0 && hand != 1)) return false;

    alignas(16) float palm_m[16];
    if (game::Object_GetHardpointWorldMatrix(human, body_slot::kPalm[hand], palm_m) < 1) return false;

    math::Vec3 palm_pos{};
    math::Quat palm_q{};
    if (!extract_rigid_frame(palm_m, &palm_pos, &palm_q)) return false;

    const game::Pose &al = r.attach_local[hand];
    const math::Vec3 attach_pos = math::load3(al.pos);
    const math::Quat attach_q = {al.quat[0], al.quat[1], al.quat[2], al.quat[3]};

    const math::Vec3 prop_world_pos = palm_pos + math::rotate(palm_q, attach_pos);
    const math::Quat prop_world_q = math::normalized(palm_q * attach_q);

    const math::Vec3 world_screen_center = prop_world_pos + math::rotate(prop_world_q, r.screen_pos);
    const math::Quat world_screen_q = math::normalized(prop_world_q * r.screen_q);

    out->center = world_screen_center;
    out->right = math::rotate(world_screen_q, math::Vec3{1.0f, 0.0f, 0.0f});
    out->up = math::rotate(world_screen_q, math::Vec3{0.0f, 1.0f, 0.0f});
    out->forward = math::rotate(world_screen_q, math::Vec3{0.0f, 0.0f, 1.0f});
    out->half_w = r.half_w;
    out->half_h = r.half_h;
    out->valid = true;
    return true;
}

bool register_pointer_surface(uint32_t surface_id, const ScreenPose &world_sp, const full_body::StageFrame &sf,
                              uint8_t hand_mask)
{
    if (!world_sp.valid || !(world_sp.half_w > 0.0f) || !(world_sp.half_h > 0.0f) || !(sf.scale > 1e-4f)) return false;

    const math::Quat w2s = math::conj(sf.stage_to_world);
    const float inv_s = 1.0f / sf.scale;

    // Map the exact world-space screen pose into OpenXR STAGE space via the
    // posed eye anchor (sf.eye_world <-> sf.head.pos, scale sf.scale).
    // ui_pointer::Surface::forward points AWAY from viewer (front normal = -forward),
    // while ScreenPose::forward is the front normal (+Z of ScreenHardpoint, toward viewer).
    ui_pointer::Surface surf{};
    surf.id = surface_id;
    surf.center = sf.head.pos + math::rotate(w2s, world_sp.center - sf.eye_world) * inv_s;
    surf.right = math::rotate(w2s, world_sp.right);
    surf.up = math::rotate(w2s, world_sp.up);
    surf.forward = -math::rotate(w2s, world_sp.forward);
    surf.half_w = world_sp.half_w * inv_s;
    surf.half_h = world_sp.half_h * inv_s;
    surf.gui_x1 = 0.0f;
    surf.gui_y1 = 0.0f;
    surf.gui_x2 = static_cast<float>(hud::kLayoutW);
    surf.gui_y2 = static_cast<float>(hud::kLayoutH);
    surf.hand_mask = hand_mask;
    ui_pointer::add_surface(surf);
    return true;
}

}  // namespace mc2vr::vr_display
