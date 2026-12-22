// VR weapons — see weapons.hpp.

#include "vr/weapons.hpp"

#include "vr/full_body.hpp"

namespace mc2vr::weapons {

bool barrel_aim(uint32_t owner)
{
    return owner != 0 && owner == full_body::tracked_character();
}

} // namespace mc2vr::weapons
