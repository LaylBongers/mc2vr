// VehicleSeatControllerBoat_Update — see seat_controller_boat.hpp.
// Follows the original (0x00698f70-0x0069921f) block by block (scalar SSE).
// The VR parts are marked "VR:".

#include "reimpl/vehicle/seat_controller_boat.hpp"

#include <cstring>

#include "game/camera.hpp"
#include "game/global.hpp"
#include "game/view_context.hpp"
#include "game/weapons.hpp"
#include "vr/steering_wheel.hpp"

namespace mc2vr::reimpl {

namespace {

using namespace game;

constexpr float kOne = 1.0f;   // [0x00b9b664]
constexpr float kHalf = 0.5f;  // [0x00bbb98c]

// The human's controller record (the paged table at 0x00df8be0).
using g_Map_00df8bf4 = Global<const uint32_t *, 0x00df8bf4u>;
using g_PageMask_00df8bb0 = Global<uint32_t, 0x00df8bb0u>;
using g_ElemSize_00df8bb4 = Global<int16_t, 0x00df8bb4u>;
using g_PageShift_00df8bb6 = Global<uint8_t, 0x00df8bb6u>;
using g_Pages_00df8c00 = Global<uint8_t *const *, 0x00df8c00u>;

// The pad's override bytes (pad +0x58 ..), as the original tests them: the pad
// exists, its +0x58 address isn't null, the byte is set.
bool key(const PadState *pad, uintptr_t off)
{
    const uintptr_t p = reinterpret_cast<uintptr_t>(pad);
    return p != 0 && p + 0x58 != 0 && reinterpret_cast<const uint8_t *>(p)[off] != 0;
}

void post(uint32_t target, uint32_t hash, float value)
{
    VehicleCmd cmd{target, hash, value, 0u};
    FUN_00538de0(&cmd);
}

} // namespace

void VehicleSeatControllerBoat_Update(SeatControllerBoat *self, uint32_t human, InputBinding *binding, float dt,
                                      uint32_t x)
{
    const uint32_t vehicle = self->vehicle;
    const int slot = PoseStore_HandleToSlot(reinterpret_cast<const void *>(g_Table_00df8be0), -1, human);
    uint8_t *record = nullptr;
    if (slot >= 0) {
        const uint32_t map = g_Map_00df8bf4::get()[slot];
        record = g_Pages_00df8c00::get()[(int32_t)map >> (g_PageShift_00df8bb6::get() & 0x1f)] +
                 ((g_PageMask_00df8bb0::get() - 1) & map) * (int32_t)g_ElemSize_00df8bb4::get();
    }
    uint8_t *component = nullptr;
    if (record != nullptr) std::memcpy(&component, record, sizeof(component));
    if (slot < 0 || record == nullptr || component == nullptr) {
        VehicleSeat_UpdateWeapon(self, human, binding, dt, x);
        return;
    }

    if (component[0x460] == 0) {
        // Throttle: axis 6 (ignored while +0x63) or the override byte +0x58.
        PadState *pad = binding->pad;
        float throttle = key(pad, 0x63) ? 0.0f : Input_GetAxis(binding, 6, 0x1a);
        const float throttle_key = key(pad, 0x58) ? kOne : 0.0f;
        if (throttle > throttle_key) {
            throttle = key(pad, 0x63) ? 0.0f : Input_GetAxis(binding, 6, 0x1a);
        } else {
            throttle = key(pad, 0x58) ? kOne : 0.0f;
        }
        // VR: the right hand's trigger while it holds the steering wheel.
        const steering_wheel::Drive wheel = steering_wheel::drive();
        if (wheel.held && wheel.throttle > throttle) throttle = wheel.throttle;
        post(vehicle, vehicle_cmd::kThrottle, throttle);

        // Brake: axis 7 or the override byte +0x59.
        pad = binding->pad;
        const float brake_key = key(pad, 0x59) ? kOne : 0.0f;
        float brake = Input_GetAxis(binding, 7, 0x1a);
        if (brake > brake_key) {
            brake = Input_GetAxis(binding, 7, 0x1a);
        } else {
            brake = key(pad, 0x59) ? kOne : 0.0f;
        }
        // VR: the left hand's trigger while it holds the steering wheel.
        if (wheel.held && wheel.brake > brake) brake = wheel.brake;
        post(vehicle, vehicle_cmd::kBrake, brake);

        // Steer: raw left stick x (+ = left).
        float steer = Input_GetAxis(binding, 9, 10);
        // VR: the held steering wheel's angle instead (+ = left, as the stick's).
        if (wheel.held) {
            steer = wheel.steer;
            steering_wheel::on_steer_posted(vehicle);
        }
        post(vehicle, vehicle_cmd::kSteer, steer);

        // Handbrake: LT.
        const bool handbrake = thunk_Input_IsDown(binding, 0x11) != 0;
        post(self->vehicle, vehicle_cmd::kHandbrake, handbrake ? kOne : 0.0f);
    }

    // A car camera on the human's slot: its view position to FUN_0054ecc0.
    std::memcpy(&component, record, sizeof(component));
    uint8_t *camera_slot = thunk_FUN_0255fb10(component);
    if (camera_slot != nullptr) {
        void *const table = *reinterpret_cast<void *const *>(g_CameraTablePtr);
        void *const controller = CameraTable_FindController(camera_slot, table);
        if (controller != nullptr && Cam_GetClassId(controller) == 8) {
            uint32_t active;
            std::memcpy(&active, camera_slot, sizeof(active));
            SeatViewRecord rec{};
            std::memcpy(rec.pos, camera_slot + active * 0x70 + 0x30, sizeof(rec.pos));
            rec.human = human;
            rec.half = kHalf;
            rec.b0 = 0;
            rec.b1 = 0;
            thunk_FUN_02536b20(&rec);
        }
    }

    VehicleSeat_UpdateWeapon(self, human, binding, dt, x);
}

} // namespace mc2vr::reimpl
