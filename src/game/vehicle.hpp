// Vehicle seats and their riders (docs/reverse_engineering/vehicle_occupancy.md):
// the lookups and the seat data the carrier reads.
#pragma once

#include <cstdint>

#include "game/camera.hpp"
#include "game/function.hpp"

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

inline const SeatParameters *SeatParameters_Find(uint32_t seat)
{
    return reinterpret_cast<const SeatParameters *>(
        ComponentStore_Find(reinterpret_cast<void *>(g_CompType_SeatParameters), seat));
}

} // namespace mc2vr::game
