// Camera shake off in the HMD — see camera_shake.hpp.

#include "hooks/camera_shake.hpp"

#include "vr/render_size.hpp"

namespace mc2vr::hooks {

void Cam_ApplyShake(game::CamShake *shake, float dt, game::Pose *pose)
{
    if (!render_size::hmd_in_use()) {
        game::CamShake_ApplyToPose(shake, dt, pose);
        return;
    }
    game::Pose discarded = *pose;
    game::CamShake_ApplyToPose(shake, dt, &discarded);
}

} // namespace mc2vr::hooks
