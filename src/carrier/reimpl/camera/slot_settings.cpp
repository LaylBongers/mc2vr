// CamSlot_ComposeSettings — see slot_settings.hpp. Follows the original
// (0x0070af10-0x0070afe4) block by block.

#include "reimpl/camera/slot_settings.hpp"

#include <cstring>

#include "game/camera.hpp"
#include "vr/first_person.hpp"

namespace mc2vr::reimpl {

using namespace game;

void CamSlot_ComposeSettings(CamSlot *slot, float dt)
{
    Cam *const camera = slot->camera;
    if (camera == nullptr) return;

    alignas(16) CamSettings live;      // the camera's settings
    alignas(16) CamSettings composed;  // what the entry gets
    Camera_GetSettings(&live, camera);
    CamRecord_Copy(&live, &composed);
    CamSlotLayer_Blend(&slot->dof_layer, &live, dt);
    CamSlotLayer_Blend(&slot->fov_layer, &live, dt);
    CamSlotLayer_Blend(&slot->lens_layer, &live, dt);

    // The lens comes from the layers.
    std::memcpy(composed.lens.dof, slot->dof_layer.out.lens.dof, sizeof(composed.lens.dof));
    composed.lens.fov = slot->fov_add + slot->fov_layer.out.lens.fov;
    composed.lens.far_z = slot->lens_layer.out.lens.far_z;
    composed.lens.near_z = slot->lens_layer.out.lens.near_z;
    // VR: the first-person camera's own near, past the near/far layer.
    if (first_person::is_view_camera(camera)) composed.lens.near_z = camera->settings.lens.near_z;  // CamHuman::cam
    CamSlot_WriteEntrySettings(&composed, slot);
}

} // namespace mc2vr::reimpl
