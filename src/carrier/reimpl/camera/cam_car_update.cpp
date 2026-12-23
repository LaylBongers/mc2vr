// CamCar_Update — see cam_car_update.hpp.
// Follows the original (0x00717ba0-0x00717c18) and CamCar_UpdateInCarView
// (0x00716480-0x00716698) block by block. The VR parts are marked "VR:".

#include "reimpl/camera/cam_car_update.hpp"

#include <bit>
#include <cstring>

#include "game/camera.hpp"
#include "game/player.hpp"
#include "game/view_context.hpp"
#include "vr/first_person.hpp"
#include "vr/seat_view.hpp"

namespace mc2vr::reimpl {

namespace {

using namespace game;

constexpr float kOne = 1.0f;                                // [0x00b9b664]
constexpr float kPi = std::bit_cast<float>(0x40490fdbu);    // [0x00b9285c]

// The working pose from a camera matrix (rows = axes, translation [12..14]),
// the serial max(old, 1) + 1 (Pose_Copy, as CamHuman_Update writes it).
void set_working_pose(Cam *cam, const float *mtx)
{
    float quat[4];
    FUN_00823400(mtx, quat);
    cam->working.pos[0] = mtx[12];
    cam->working.pos[1] = mtx[13];
    cam->working.pos[2] = mtx[14];
    std::memcpy(cam->working.quat, quat, sizeof(quat));
    const uint32_t serial = cam->working.serial;
    cam->working.serial = (serial > 1u ? serial : 1u) + 1;
}

// CamCar_UpdateInCarView (0x00716480, stdcall(camera)): the hood camera.
// The vehicle pose with the preset's offset (rotated by the vehicle) and a
// local pitch, or with look-back the reverse offset and pitch turned by pi.
void CamCar_UpdateInCarView(CamCar *self)
{
    Pose vehicle;
    if (!PoseStore_GetPoseByHandle(self->cam.target_handle, &vehicle)) {
        return;
    }
    float local_m[16];
    Matrix_Copy3x4(reinterpret_cast<const float *>(g_CameraPoseClearBlock), local_m);
    float q[4];
    D3DXQuaternionNormalize(q, vehicle.quat);
    float vehicle_m[16];
    D3DXMatrixRotationQuaternion(vehicle_m, q);
    vehicle_m[12] = vehicle.pos[0];
    vehicle_m[13] = vehicle.pos[1];
    vehicle_m[14] = vehicle.pos[2];
    vehicle_m[15] = kOne;

    const float *offset;
    if (self->look_back != 0) {
        D3DXMatrixRotationX(local_m, self->fp_reverse_pitch);
        float turn[16];
        D3DXMatrixMultiply(local_m, local_m, D3DXMatrixRotationY(turn, kPi));
        offset = self->fp_reverse_offset;
    } else {
        Matrix_Copy3x4(reinterpret_cast<const float *>(g_CameraPoseClearBlock), local_m);
        D3DXMatrixRotationX(local_m, self->fp_pitch);
        offset = self->fp_offset;
    }
    float rotated[3];
    D3DXVec3TransformNormal(rotated, offset, vehicle_m);
    vehicle_m[12] = vehicle_m[12] + rotated[0];
    vehicle_m[13] = vehicle_m[13] + rotated[1];
    vehicle_m[14] = vehicle_m[14] + rotated[2];

    Pose local;
    local.pos[0] = local_m[12];
    local.pos[1] = local_m[13];
    local.pos[2] = local_m[14];
    local.serial = 1;
    FUN_00823400(local_m, local.quat);
    Pose parent;
    parent.pos[0] = vehicle_m[12];
    parent.pos[1] = vehicle_m[13];
    parent.pos[2] = vehicle_m[14];
    parent.serial = 1;
    FUN_00823400(vehicle_m, parent.quat);
    Pose composed{};  // deviation: serial 0 (uninitialised in the original)
    const Pose *out = Pose_Compose(&composed, &parent, &local);

    self->cam.working.pos[0] = out->pos[0];
    self->cam.working.pos[1] = out->pos[1];
    self->cam.working.pos[2] = out->pos[2];
    std::memcpy(self->cam.working.quat, out->quat, sizeof(out->quat));
    const uint32_t old = self->cam.working.serial;
    self->cam.working.serial = (old > out->serial ? old : out->serial) + 1;
    self->look_back = 0;
}

} // namespace

void CamCar_Update(CamCar *self, float dt)
{
    // VR: the first-person seat view (docs/vehicle_first_person.md). Like the
    // in-car view: no switch blend, no obstruction pass; the view never moves
    // without the vehicle or the head (no toggle, no look-back).
    if (seat_view::active_for(self)) {
        float mtx[16];
        if (seat_view::seat_camera(self->cam.target_handle, self->character, mtx)) {
            self->view_toggle = 0;
            self->look_back = 0;
            self->cam.switch_blend_time = 0.0f;
            self->cam.obstruction = 0;
            self->cam.settings.lens.near_z = first_person::kNearPlane;  // the own body must not be clipped
            first_person::on_view_camera(self);  // CamSlot_ComposeSettings: this near wins over the slot's layer
            set_working_pose(&self->cam, mtx);
            Cam_Update(&self->cam, dt);
            return;
        }
    }

    if (self->view_toggle != 0) {
        self->view_mode = self->view_mode == 0 ? 1 : 0;
        CamCar_Reset(self);
    }
    if (self->view_mode == 1) {
        self->cam.switch_blend_time = 0.0f;
        self->cam.obstruction = 0;
        CamCar_UpdateInCarView(self);
    } else {
        self->cam.obstruction = 1;
        CamCar_UpdateOrbitView(self, dt);
    }
    Cam_Update(&self->cam, dt);
}

} // namespace mc2vr::reimpl
