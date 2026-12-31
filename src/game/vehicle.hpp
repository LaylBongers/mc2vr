// Vehicle seats and their riders (docs/reverse_engineering/vehicle_occupancy.md):
// the lookups and the seat data the carrier reads.
#pragma once

#include <cstddef>
#include <cstdint>

#include "game/camera.hpp"
#include "game/function.hpp"
#include "game/input.hpp"

namespace mc2vr::game {

// The seat a rider sits in (relation g_Rel_RiderSeat), EAX = rider handle ->
// the seat handle, 0 = none. The row exists from the enter request until
// Vehicle_DetachFromSeat.
inline constexpr Function<uint32_t(uint32_t rider)> Rider_GetSeat{"Rider_GetSeat", 0x004e0c90u, {EAX}};

// SeatParameters (g_CompType_SeatParameters, a 0x14-byte record per seat;
// ComponentStore_Find returns the record).
inline constexpr uintptr_t g_CompType_SeatParameters = 0x017bc808u;
struct SeatParameters {
    uint32_t flags;           // +0x00: kSeat* bits
    uint32_t stow_seat;       // +0x04: uStowSeat (hash)
    float toss_speed_change;  // +0x08
    float min_ditch_speed;    // +0x0c
    uint32_t die_action;      // +0x10: SeatDieAction
};
static_assert(sizeof(SeatParameters) == 0x14);
inline constexpr uint32_t kSeatDriver = 1u << 0;         // bIsDriverSeat
inline constexpr uint32_t kSeatGunner = 1u << 1;         // bIsGunnerSeat
inline constexpr uint32_t kSeatRiderInvisible = 1u << 7; // bIsRiderInvisible: the rider's instance is hidden (enclosed seat)

// ---- seat controllers and driving (docs/reverse_engineering/vehicle_steering.md)

// The car seat controller (VehicleSeatControllerCar_vtbl 0x00bcdcb0, a
// ControllerPlayer variant): the fields its update reads.
struct SeatControllerCar {
    uint8_t x00[0x14];
    uint32_t vehicle;      // +0x14: the vehicle handle (the commands' target)
    uint8_t x18[0x30 - 0x18];
    uint8_t throttle_cap;  // +0x30: throttle capped at 0.1 (set at creation from 0x017c5654)
};
static_assert(offsetof(SeatControllerCar, vehicle) == 0x14 && offsetof(SeatControllerCar, throttle_cap) == 0x30);

// VehicleSeatControllerCar_Update (vtable +0x0c): thiscall(controller; human,
// binding, dt, x), ret 0x10. Reimplemented: reimpl/vehicle/seat_controller_car.hpp.
inline constexpr Function<void(SeatControllerCar *self, uint32_t human, InputBinding *binding, float dt, uint32_t x)>
    VehicleSeatControllerCar_Update{"VehicleSeatControllerCar_Update", 0x00698810u, {ECX, STK, STK, STK, STK},
                                    Pops{16}};

// The boat seat controller (VehicleSeatControllerBoat_vtbl 0x00bcdcd0, a
// ControllerPlayer variant): the fields its update reads.
struct SeatControllerBoat {
    uint8_t x00[0x14];
    uint32_t vehicle;  // +0x14: the vehicle handle (the commands' target)
};
static_assert(offsetof(SeatControllerBoat, vehicle) == 0x14);

// VehicleSeatControllerBoat_Update (vtable +0x0c): thiscall(controller; human,
// binding, dt, x), ret 0x10. Reimplemented: reimpl/vehicle/seat_controller_boat.hpp.
inline constexpr Function<void(SeatControllerBoat *self, uint32_t human, InputBinding *binding, float dt, uint32_t x)>
    VehicleSeatControllerBoat_Update{"VehicleSeatControllerBoat_Update", 0x00698f70u, {ECX, STK, STK, STK, STK},
                                     Pops{16}};

// A vehicle command {target, hash, value, x}: VehicleCmdQueue_Post (ESI =
// record) queues it for the vehicle's components (CarPhysics_HandleDriveCommand).
struct VehicleCmd {
    uint32_t target;
    uint32_t hash;
    float value;
    uint32_t x;
};
static_assert(sizeof(VehicleCmd) == 0x10);
inline constexpr Function<void(const VehicleCmd *cmd)> VehicleCmdQueue_Post{"VehicleCmdQueue_Post", 0x00538d50u,
                                                                              {ESI}};
// Boat vehicle command queue post (100-entry queue at 0x011c14a0, ESI = record):
// VehicleSeatControllerBoat_Update queues throttle/brake/steer/handbrake here.
inline constexpr Function<void(const VehicleCmd *cmd)> FUN_00538de0{"FUN_00538de0", 0x00538de0u, {ESI}};
namespace vehicle_cmd {
inline constexpr uint32_t kThrottle = 0x7d3b632cu;
inline constexpr uint32_t kBrake = 0x0490757fu;
inline constexpr uint32_t kHandbrake = 0x37086e0au;
inline constexpr uint32_t kSteer = 0x3483dbf1u;     // + = left
inline constexpr uint32_t kVertical = 0x574220acu;
}  // namespace vehicle_cmd

// The 0x24-byte event the car controller posts to the human / vehicle
// {+0 target, +4 source, +8 hash, +0xc value, 0...} (camera look, the
// throttle - brake event 0x35924710). Thunk to relocated native code.
struct SeatEvent {
    uint32_t target;
    uint32_t source;
    uint32_t hash;
    float value;
    uint32_t rest[5];
};
static_assert(sizeof(SeatEvent) == 0x24);
inline constexpr Function<void(const SeatEvent *ev)> thunk_FUN_02533190{"thunk_FUN_02533190", 0x004bdd50u, {ECX}};
// The car controller's tail (thunks to relocated native code): EAX = the
// human's controller component -> its camera slot (or 0); the slot's view
// position + the human + 0.5 to FUN_0054ecc0 (ESI = record).
inline constexpr Function<uint8_t *(void *component)> thunk_FUN_0255fb10{"thunk_FUN_0255fb10", 0x006a3860u, {EAX}};
struct SeatViewRecord {
    float pos[3];
    uint32_t human;
    float half;
    uint8_t b0, b1;
    uint8_t pad[2];
};
static_assert(sizeof(SeatViewRecord) == 0x18);
inline constexpr Function<void(const SeatViewRecord *rec)> thunk_FUN_02536b20{"thunk_FUN_02536b20", 0x0054ecc0u, {ESI}};
// ESI = camera object, EDI = g_CameraTable -> the slot's controller (+0x200), 0 = none.
inline constexpr Function<void *(void *camera, void *table)> CameraTable_FindController{
    "CameraTable_FindController", 0x0070f660u, {ESI, EDI}};
inline constexpr uintptr_t g_CameraTablePtr = 0x011751b0u;  // the camera table the controller is looked up in
// A camera's class id (Cam_vtbl slot 11, +0x2c): human 6, heli 7, car 8, turret 9, tank 10.
inline constexpr Method<int(void *camera)> Cam_GetClassId{"Cam_GetClassId", 0x2c, {ECX}};

// The shared seat weapon update every seat controller ends in: thiscall(controller;
// human, binding, dt, x), ret 0x10.
inline constexpr Function<void(void *controller, uint32_t human, InputBinding *binding, float dt, uint32_t x)>
    VehicleSeat_UpdateWeapon{"VehicleSeat_UpdateWeapon", 0x00697700u, {ECX, STK, STK, STK, STK}, Pops{16}};

// The per-human record the car controller reads (a paged relation table:
// PoseStore_HandleToSlot(ESI = 0x00df8be0) -> index -> map -> page): its first
// dword is the human's controller component, whose byte +0x460 suspends the
// seat's driving input.
inline constexpr uintptr_t g_Table_00df8be0 = 0x00df8be0u;

// ---- car physics: the steering wheel angle (docs/reverse_engineering/vehicle_steering.md#physics)

// The car physics action (vtable 0x00baa360, at its component +0x158; a Havok
// action stepped with the world): the fields CarWheel_UpdateSteer reads.
namespace car_action {
inline constexpr uintptr_t kThrottle = 0x2c;       // f32: the drive block's throttle
inline constexpr uintptr_t kBrake = 0x30;          // f32: the drive block's brake
inline constexpr uintptr_t kSpeedFrac = 0x16c;     // f32: speed / max speed
inline constexpr uintptr_t kSpeedKmh = 0x174;      // f32
inline constexpr uintptr_t kSteerSpeed = 0x188;    // f32 (probably SteerSpeed): the rate limit's high-speed rate
inline constexpr uintptr_t kSteerInertia = 0x18c;  // f32 (probably SteeringInertia): < 0 = rate-limited
inline constexpr uintptr_t kSpeedLoss = 0x190;     // f32 (probably HighSpeedSteerLoss)
inline constexpr uintptr_t kLossNoThrottle = 0x194;// f32: the loss's factor coasting with the brake on
inline constexpr uintptr_t kLossCoasting = 0x198;  // f32: ... coasting without
inline constexpr uintptr_t kNoInputInertia = 0x19c;// f32 (probably SteerNoInputInertia)
inline constexpr uintptr_t kDiffSignInertia = 0x1a0;// f32 (probably SteerDiffSignInertia)
inline constexpr uintptr_t kLowSpeedRate = 0x1c8;  // f32 (probably LowSpeedSteerSpeed)
inline constexpr uintptr_t kLowSpeedLimit = 0x1cc; // f32: km/h below which the low-speed rate blends in
inline constexpr uintptr_t kChassis = 0x260;       // rigid body*: its rotation's columns at +0xe0 / +0xf0 / +0x100
inline constexpr uintptr_t kComponent = 0x268;     // the car physics component (its +0x10: the owner's handle)
}  // namespace car_action
inline constexpr uintptr_t kComponentOwner = 0x10;  // a component's owner handle
// A wheel of the action (action +0x54[i]).
namespace car_wheel {
inline constexpr uintptr_t kSteerNorm = 0x0c;     // f32: applied angle / max angle (+ = right)
inline constexpr uintptr_t kSide = 0x60;          // vec3: axle x the chassis up
inline constexpr uintptr_t kAxle = 0x6c;          // vec3: the steered axle, world
inline constexpr uintptr_t kVisualAngle = 0x84;   // f32: eased toward the applied angle (the meshes)
inline constexpr uintptr_t kApplied = 0x90;       // f32: the applied steer angle, radians
inline constexpr uintptr_t kMaxAngle = 0x10c;     // f32: SteerMaxAngle, radians
inline constexpr uintptr_t kSteered = 0x120;      // u8: the frame follows the steer
}  // namespace car_wheel

// CarWheel_UpdateSteer: ESI = wheel, EDI = action, stack (dt, rigid body,
// steer in), ret 0xc. Reimplemented: reimpl/vehicle/car_wheel_steer.hpp.
inline constexpr Function<void(uint8_t *wheel, uint8_t *action, float dt, uint8_t *body, float steer_in)>
    CarWheel_UpdateSteer{"CarWheel_UpdateSteer", 0x0044f6c0u, {ESI, EDI, STK, STK, STK}, Pops{12}};
// cur eased toward target: XMM0 = inertia, XMM2 = dt, cdecl (cur, target), result XMM0.
inline constexpr Function<float(float inertia, float dt, float cur, float target)> Math_DampToward{
    "Math_DampToward", 0x00714eb0u, {XMM0, XMM2, STK, STK}, RET_XMM0};
// out = the 3x3 rotation (columns 16 bytes apart) at m times v: ECX = out, stdcall (m, v), ret 8.
inline constexpr Function<void(float *out, const float *m, const float *v)> FUN_0088ed80{
    "FUN_0088ed80", 0x0088ed80u, {ECX, STK, STK}, Pops{8}};

inline const SeatParameters *SeatParameters_Find(uint32_t seat)
{
    return reinterpret_cast<const SeatParameters *>(
        ComponentStore_Find(reinterpret_cast<void *>(g_CompType_SeatParameters), seat));
}

} // namespace mc2vr::game
