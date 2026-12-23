// VehicleSeatControllerCar_Update — see seat_controller_car.hpp.
// Follows the original (0x00698810-0x00698f1b) block by block (scalar SSE).
// The VR parts are marked "VR:".

#include "reimpl/vehicle/seat_controller_car.hpp"

#include <bit>
#include <cmath>
#include <cstring>

#include "game/camera.hpp"
#include "game/global.hpp"
#include "game/view_context.hpp"
#include "game/weapons.hpp"
#include "vr/steering_wheel.hpp"

namespace mc2vr::reimpl {

namespace {

using namespace game;

constexpr float kOne = 1.0f;                                     // [0x00b9b664]
constexpr float kHalf = 0.5f;                                    // [0x00bbb98c]
constexpr float kThrottleCap = std::bit_cast<float>(0x3dcccccdu); // [0x00b92b58] 0.1
constexpr float kTableSteps = 8192.0f;                           // [0x00bea6e0]
constexpr float kSqrt2 = std::bit_cast<float>(0x3fb504f3u);      // [0x00bea980]

using DAT_00d68ac0 = Global<float, 0x00d68ac0u>;  // 2 pi (the steer gate's turn)
using DAT_00d68ba4 = Global<float, 0x00d68ba4u>;  // 2 pi (the vertical gate's turn)
using DAT_00dfcb5c = Global<float, 0x00dfcb5c>;   // -1.0 (the gates' lower clamp)

// The human's controller record (the paged table at 0x00df8be0).
using g_Map_00df8bf4 = Global<const uint32_t *, 0x00df8bf4u>;
using g_PageMask_00df8bb0 = Global<uint32_t, 0x00df8bb0u>;
using g_ElemSize_00df8bb4 = Global<int16_t, 0x00df8bb4u>;
using g_PageShift_00df8bb6 = Global<uint8_t, 0x00df8bb6u>;
using g_Pages_00df8c00 = Global<uint8_t *const *, 0x00df8c00u>;

// The pad's override bytes (pad +0x58 ..; writer unknown), as the original
// tests them: the pad exists, its +0x58 address isn't null, the byte is set.
bool key(const PadState *pad, uintptr_t off)
{
    const uintptr_t p = reinterpret_cast<uintptr_t>(pad);
    return p != 0 && p + 0x58 != 0 && reinterpret_cast<const uint8_t *>(p)[off] != 0;
}

float atan2f_d(float y, float x) { return (float)std::atan2((double)y, (double)x); }

void post(uint32_t target, uint32_t hash, float value, uint32_t x)
{
    VehicleCmd cmd{target, hash, value, x};
    VehicleCmdQueue_Post(&cmd);
}

void post_event(uint32_t target, uint32_t source, uint32_t hash, float value)
{
    SeatEvent ev{};
    ev.target = target;
    ev.source = source;
    ev.hash = hash;
    ev.value = value;
    thunk_FUN_02533190(&ev);
}

// An analog of the pad's {positive, negative} axis pair through the gate of
// both sticks' axes: (1 - r)·v + sqrt2·r·(sin or cos of the stick's angle).
// steer: v = x, the table read a quarter turn back (cos); vertical: v = y (sin).
float gate(float v, float r, float angle, float turn, int quarter)
{
    const int idx = ((int)(kTableSteps / turn * angle + kHalf) - quarter) & 0x1fff;
    return g_SineTable::at(idx) * r * kSqrt2;
}

} // namespace

void VehicleSeatControllerCar_Update(SeatControllerCar *self, uint32_t human, InputBinding *binding, float dt,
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
        // The right stick: camera look to the human.
        post_event(human, 0, 0x4bd465c7u, Input_GetAxis(binding, 0xe, 0xd) * kHalf);
        post_event(human, 0, 0x574220acu, Input_GetAxis(binding, 0xf, 0x10) * kHalf);

        // Throttle: the axis (ignored while +0x63) or the override byte +0x58.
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
        if (self->throttle_cap != 0 && !(kThrottleCap > throttle)) throttle = kThrottleCap;
        post(vehicle, vehicle_cmd::kThrottle, throttle, x);

        // Brake: the axis (ignored while +0x5e) or the override byte +0x59.
        pad = binding->pad;
        float brake = key(pad, 0x5e) ? 0.0f : Input_GetAxis(binding, 7, 0x1a);
        const float brake_key = key(pad, 0x59) ? kOne : 0.0f;
        if (brake > brake_key) {
            brake = key(pad, 0x5e) ? 0.0f : Input_GetAxis(binding, 7, 0x1a);
        } else {
            brake = key(pad, 0x59) ? kOne : 0.0f;
        }
        // VR: the left hand's trigger while it holds the steering wheel.
        if (wheel.held && wheel.brake > brake) brake = wheel.brake;
        post(vehicle, vehicle_cmd::kBrake, brake, x);

        // Handbrake: LT, or the override byte +0x63.
        const bool handbrake = thunk_Input_IsDown(binding, 0x11) || key(binding->pad, 0x63);
        post(vehicle, vehicle_cmd::kHandbrake, handbrake ? kOne : 0.0f, x);

        // Steer: the left stick's x through the gate, ± the override bytes +0x5a / +0x5b.
        pad = binding->pad;
        float steer_keys = 0.0f;
        if (pad != nullptr) {
            if (key(pad, 0x5a)) steer_keys = kOne;
            if (key(pad, 0x5b)) steer_keys = steer_keys - kOne;
        }
        {
            const float sx = Input_GetAxis(binding, 9, 10);
            const float sy = Input_GetAxis(binding, 0xc, 0xb);
            const float r = (float)Float_Sqrt(sy * sy + sx * sx);
            float angle = 0.0f;
            if (sx != 0.0f || sy != 0.0f) angle = atan2f_d(sy, sx);
            float steer = (kOne - r) * sx - gate(sx, r, angle, DAT_00d68ac0::get(), 0x800);
            const float lo = DAT_00dfcb5c::get();
            if (lo > steer) {
                steer = lo;
            } else if (steer > kOne) {
                steer = kOne;
            }
            steer = steer + steer_keys;
            // VR: the held steering wheel's angle instead (+ = left, as the stick's).
            if (wheel.held) {
                steer = wheel.steer;
                steering_wheel::on_steer_posted(vehicle);  // its physics follows the wheel directly
            }
            post(vehicle, vehicle_cmd::kSteer, steer, x);
        }

        // Vertical: the left stick's y through the gate, ± the override bytes.
        {
            const float sx = Input_GetAxis(binding, 9, 10);
            const float sy = Input_GetAxis(binding, 0xc, 0xb);
            const float r = (float)Float_Sqrt(sy * sy + sx * sx);
            float angle = 0.0f;
            if (sx != 0.0f || sy != 0.0f) angle = atan2f_d(sy, sx);
            float v = gate(sy, r, angle, DAT_00d68ba4::get(), 0) + (kOne - r) * sy;
            const float lo = DAT_00dfcb5c::get();
            if (lo > v) {
                v = lo;
            } else if (v > kOne) {
                v = kOne;
            }
            pad = binding->pad;
            if (pad != nullptr && reinterpret_cast<uintptr_t>(pad) + 0x58 != 0) {
                const uint8_t *b = reinterpret_cast<const uint8_t *>(pad);
                v = v - (b[0x58] != 0 ? lo : 0.0f);
                v = v - (b[0x59] != 0 ? kOne : 0.0f);
                v = (b[0x63] != 0 ? kOne : 0.0f) + v;
                v = (b[0x64] != 0 ? lo : 0.0f) + v;
            }
            post(self->vehicle, vehicle_cmd::kVertical, v, x);
        }

        // Throttle - brake to the vehicle.
        post_event(self->vehicle, human, 0x35924710u, throttle - brake);
    }

    // A car camera on the human's slot: its view position to FUN_0054ecc0.
    uint8_t *camera_slot = thunk_FUN_0255fb10(component);
    if (camera_slot != nullptr) {
        void *const table = *reinterpret_cast<void *const *>(g_CameraTablePtr);
        void *const controller = CameraTable_FindController(camera_slot, table);
        if (controller != nullptr) {
            if (Cam_GetClassId(controller) == 8) {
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
    }

    VehicleSeat_UpdateWeapon(self, human, binding, dt, x);
}

} // namespace mc2vr::reimpl
