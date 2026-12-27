// AnimationTable files (type `AnimationTable`) and the best-match lookup the engine resolves clips
// with (docs/reverse_engineering/vehicle_seat_animations.md): the action table (action -> handle)
// and the vehicle animation table (handle + vehicle + seat -> clip), so a vehicle seat's clip can be
// found offline.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "assets/common.hpp"

namespace mc2vr::assets {

class WadReader;

inline const std::uint32_t TYPE_ANIMATION_TABLE = 0x207359C7;   // name_hash("AnimationTable")
inline const std::uint32_t ANIM_TABLE_ANY = 0x27DE7135;         // row 0's key cells: the wildcard
inline const std::uint32_t ACTION_TABLE = 0x6802C321;           // ActionTable
inline const std::uint32_t VEHICLE_ANIMATION_TABLE = 0x182624E1;
inline const std::uint32_t DEFAULT_RIDER_CLIP = 0x9D886544;     // RiderAnim_LookupVehicleTable's fallback
inline const std::uint32_t STANCE_IN_VEHICLE = 0x5E2CD838;      // InVehicle
inline const std::uint32_t ACTION_IDLE = 0xB4DA003B;            // idle

// UCFX INFO {u16 6, u16 columns, u16 rows}, TYPE {name NUL, u16 type} per column, optional ASTO,
// VALU rows x columns u32, row-major. Row 0 is the wildcard row (key cells ANIM_TABLE_ANY, value
// cells the defaults).
struct AnimationTable {
    enum ColumnType : std::uint16_t { Int = 2, Float = 3, Hash = 4, Strings = 8 };
    struct Column {
        std::string name;
        std::uint16_t type = 0;
    };
    std::vector<Column> columns;
    std::vector<std::vector<std::uint32_t>> rows;
    Bytes asto;   // the clip lists Strings cells index (raw)

    static AnimationTable read(const Bytes &file);
    // The column of that name, -1 if none.
    int column(std::string_view name) const;
    // AnimationTable_FindBestRow over the given key columns: the rows (from 1) whose every key cell
    // equals the key's value or row 0's (the wildcard); +2 per exact cell, +1 per wildcard; the
    // highest wins, the first on ties. -1 if no row matches. Columns not in the key aren't looked at.
    int find_best(const std::vector<std::pair<int, std::uint32_t>> &key) const;
    // The same with columns by name (FormatError for a column the table lacks).
    int find_best(const std::vector<std::pair<std::string, std::uint32_t>> &key) const;
    std::uint32_t cell(int row, std::string_view column) const;
};

// What a rider in a vehicle seat plays for an action: the action table's AnimationHandles for
// {Stance InVehicle, Seat, Action}, then the vehicle table's Animation for {Handle, VehicleClass,
// VehicleName, SeatName} (the vehicle's VehicleAnimationSet, the seat's SeatLink.NAME). `handle` 0
// and `clip` DEFAULT_RIDER_CLIP where a table has no row (`fallback` set). `own`: the action row
// names this seat and action exactly (not a wildcard row that any seat or action falls to).
struct SeatClip {
    std::uint32_t handle = 0;
    std::uint32_t clip = DEFAULT_RIDER_CLIP;
    bool fallback = true;
    bool own = false;
};
SeatClip seat_clip(const AnimationTable &actions, const AnimationTable &vehicles, std::uint32_t vehicle_class,
                   std::uint32_t vehicle_name, std::uint32_t seat, std::uint32_t action = ACTION_IDLE);

// A table by name hash from a wad (nullopt if it has none).
std::optional<AnimationTable> find_animation_table(const WadReader &wad, std::uint32_t name);

}  // namespace mc2vr::assets
