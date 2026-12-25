// See material_flags.hpp.

#include "reimpl/render/material_flags.hpp"

#include "game/scene_objects.hpp"

namespace mc2vr::reimpl {

uint32_t PgMaterial_UnpackFlags(uint32_t serialized)
{
    const uint32_t s = serialized & 0xffffu;  // PgMaterial_Read sign-extends the u16

    uint32_t blend = 0;
    switch (s & 7u) {
    case 1: blend = 0x1; break;  // alpha blend
    case 2: blend = 0x2; break;  // additive
    case 3: blend = 0x4; break;  // subtractive
    case 4: blend = 0x8; break;  // reverse subtractive
    default: break;              // 0, 5-7: opaque
    }
    uint32_t flags = (s & 0x818u) << 3      // alpha test, two-sided, stencil mask
                     | (s & 0x780u) << 1    // cast shadow, refraction, hidden, no fade blend
                     | (s >> 1 & 0x30u)     // the source factor
                     | blend;
    // Mod: first_person_hidden.
    if (s & game::kSerializedFirstPersonHidden) flags |= game::kMaterialFirstPersonHidden;
    return flags;
}

}  // namespace mc2vr::reimpl
