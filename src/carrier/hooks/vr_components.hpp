// The mod's own template components registered with the engine (docs/mod_assets.md "VR
// components", docs/reverse_engineering/component_stores.md "Our components"): per row type below
// a component store (a cloned stock store vtable with its own row size and name) and a by-name
// field reader (g_TdbFieldReaderMap), added after ComponentSystem_Init, so the `world` TDB's COMP
// chunks of those types fill them as the stock ones fill theirs. A lookup goes through
// ComponentStore_Find: an object's own row, else its template's.
//
// The carrier's side of the contract only: the row structs, the field names each reader asks the
// data's schm for and the defaults it falls back to live here, as the engine's own readers carry
// theirs (the definitions the toolchain writes from are assets/components/*.toml; nothing is
// shared, docs/code_structure.md). The first row of each type compares the data's schm with the
// reader and logs any drift (component_stores.md "Our components").
#pragma once

#include <cstddef>
#include <cstdint>

namespace mc2vr::vr_components {

// VrDisplay: on a diegetic VR display prop template (e.g. MC2VR PDA).
struct VrDisplay {
    std::uint32_t screen_hardpoint;   // ScreenHardpoint, default HP_VR_Screen
    std::uint32_t grip_hardpoint;     // GripHardpoint, default HP_VR_Grip
    float screen_width;               // ScreenWidth (meters), default 0.192
    float screen_height;              // ScreenHeight (meters), default 0.108
    std::int32_t interactive;         // Interactive, default 1
};

// VrSeat: on a seat template (a SeatLink child). Its hips are the vehicle model's hardpoint
// HP_VR_SeatHips_<seat hardpoint> (vr/seat_view.cpp).
struct VrSeat {
    std::int32_t has_hips;   // HasHips, default 1
};

// VrSteeringWheel.ControlType.
enum class ControlType : std::int32_t { Wheel = 0, Handlebars = 1 };

// VrSteeringWheel: on a steering control template (vr/steering_wheel_object).
struct VrSteeringWheel {
    std::uint32_t rim_hardpoint;   // RimHardpoint, default HP_VR_Rim
    float lock_angle;              // LockAngle (degrees each way), default 90
    std::int32_t control_type;     // ControlType, default Wheel
};

// VrWeapon: on a gun template (vr/support_grip.hpp).
struct VrWeapon {
    std::int32_t one_handed;   // OneHanded, default 0
    float support_start;       // SupportStart, default 0.30
    float support_end;         // SupportEnd, default 0.85
};

// The registered types, in registration order (alphabetical, matching assets/components/*.toml).
enum class Type : std::size_t { VrDisplay, VrSeat, VrSteeringWheel, VrWeapon, Count };
template <class Row>
struct TypeOf;
template <>
struct TypeOf<VrDisplay> {
    static constexpr Type value = Type::VrDisplay;
};
template <>
struct TypeOf<VrSeat> {
    static constexpr Type value = Type::VrSeat;
};
template <>
struct TypeOf<VrSteeringWheel> {
    static constexpr Type value = Type::VrSteeringWheel;
};
template <>
struct TypeOf<VrWeapon> {
    static constexpr Type value = Type::VrWeapon;
};

}  // namespace mc2vr::vr_components

namespace mc2vr::hooks {

// InlineHook on ComponentSystem_Init (registration after it returns) and a MidHook in
// TdbResource_Load after the rows are read (the per-component row counts, logged).
void install_vr_components();

namespace vr_components {

// The row of a component type for an object or template handle (its own, else its template's),
// null if it has none.
const void *find_row(::mc2vr::vr_components::Type type, uint32_t handle);

template <class Row>
const Row *find(uint32_t handle)
{
    return static_cast<const Row *>(find_row(::mc2vr::vr_components::TypeOf<Row>::value, handle));
}

}  // namespace vr_components

}  // namespace mc2vr::hooks
