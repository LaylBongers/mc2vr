// The two-handed grip's geometry (docs/weapons.md "Two-handed grip"): where
// on the other hand's gun a support hand may grip, in weapon space (the gun
// frame == the main palm frame: the weapon origin is its grip).
//
// The rule, per gun:
//   - a one-handed class (kOneHandedClasses: its EquipmentClass, Equipment
//     +0x04, the hashed category word): no two-handed grip;
//   - else an off-hand point (the gun template's OffhandEquipLocalHardpoint,
//     weapons::offhand_point): the support hand snaps to that fixed point,
//     within kPointReach of the palm;
//   - else the barrel segment: the closest point of grip -> muzzle between
//     kSegmentStart and kSegmentEnd of its length, within kSegmentReach.
#pragma once

#include "vr/vec_math.hpp"

namespace mc2vr::support_grip {

using math::Vec3;

// The barrel segment: fractions of grip -> muzzle (rifle muzzle at 0.62 m:
// 0.19..0.53 m in front of the grip) and the palm's reach to it (m,
// character metres).
inline constexpr float kSegmentStart = 0.30f;
inline constexpr float kSegmentEnd = 0.85f;
inline constexpr float kSegmentReach = 0.12f;
// A fixed off-hand point: the palm's reach to it (m).
inline constexpr float kPointReach = 0.15f;
// Gun classes held one-handed only: the EquipmentClass words (hashed with
// Lti_LazyNameHash, game::bone_name_hash). The stock guns' classes (the world,
// read offline 2026-12-27): "Pistol" (pistols, machine pistols incl. the Uzi
// and TMP, the flare and laser designators), "Rifle" (rifles, shotguns, the
// SMGs, MGs, the grenade launcher), "Rocket" (the RPG family, the Stinger).
inline constexpr const char *kOneHandedClasses[] = {"pistol"};
// A muzzle or off-hand point closer than this to the grip is no geometry.
inline constexpr float kMinOffset = 0.05f;

enum class Kind { kNone, kPoint, kSegment };

struct Geometry {
    Kind kind;
    Vec3 point;   // kPoint: the off-hand point
    Vec3 muzzle;  // kSegment: the muzzle (the segment's far end); else as found
};

// one_handed: the gun's class is in kOneHandedClasses; has_point /
// has_muzzle: the hardpoint resolved on the gun.
inline Geometry classify(bool one_handed, bool has_point, Vec3 point, bool has_muzzle, Vec3 muzzle)
{
    Geometry g{Kind::kNone, point, muzzle};
    if (one_handed) return g;
    if (has_point && math::length(point) >= kMinOffset) {
        g.kind = Kind::kPoint;
    } else if (has_muzzle && math::length(muzzle) >= kMinOffset) {
        g.kind = Kind::kSegment;
    }
    return g;
}

struct Hit {
    bool ok;     // within reach
    Vec3 grab;   // the grab point (weapon space)
    float t;     // kSegment: fraction of grip -> muzzle; kPoint: 0
    float dist;  // palm to grab point (m)
    float reach;
};

// The palm (weapon space) against the gun's support geometry.
inline Hit hit(const Geometry &g, Vec3 palm)
{
    Hit r{false, {}, 0.0f, 0.0f, 0.0f};
    switch (g.kind) {
    case Kind::kNone:
        return r;
    case Kind::kPoint:
        r.grab = g.point;
        r.reach = kPointReach;
        break;
    case Kind::kSegment: {
        float t = math::dot(palm, g.muzzle) / math::dot(g.muzzle, g.muzzle);
        t = t < kSegmentStart ? kSegmentStart : t > kSegmentEnd ? kSegmentEnd : t;
        r.t = t;
        r.grab = g.muzzle * t;
        r.reach = kSegmentReach;
        break;
    }
    }
    r.dist = math::distance(palm, r.grab);
    r.ok = r.dist < r.reach;
    return r;
}

inline const char *kind_name(Kind k)
{
    return k == Kind::kPoint ? "off-hand point" : k == Kind::kSegment ? "barrel segment" : "none";
}

}  // namespace mc2vr::support_grip
