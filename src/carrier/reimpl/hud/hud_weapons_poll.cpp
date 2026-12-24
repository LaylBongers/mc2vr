// HudWeapons_PollChanged — see hud_weapons_poll.hpp.

#include "reimpl/hud/hud_weapons_poll.hpp"

#include "game/weapons.hpp"
#include "vr/weapons.hpp"

namespace mc2vr::reimpl {

namespace {

using game::runtime_inventory::kObject08;
using game::runtime_inventory::kPrevPrimary;
using game::runtime_inventory::kPrevSecondary;
using game::runtime_inventory::kPrimary;
using game::runtime_inventory::kSecondary;

uint32_t u32(const uint8_t *p, uintptr_t off)
{
    return *reinterpret_cast<const uint32_t *>(p + off);
}

const uint8_t *inventory(uint32_t human)
{
    return game::ComponentStore_FindData(reinterpret_cast<const void *>(game::g_Store_RuntimeInventory), human);
}

// VR: the hand-aim state of the current gun the HUD last showed (one HUD).
const game::ReticleState *g_aim_state_of = nullptr;
bool g_hand_aimed = false;

} // namespace

bool HudWeapons_PollChanged(game::ReticleState *self, uint32_t, uint32_t)
{
    self->dirty &= ~(game::kReticleDirtyCurrent | game::kReticleDirtyHolstered | game::kReticleDirtySecondary);
    const uint32_t owner = self->owner;
    uint32_t current, holstered = 0, secondary;

    const int slot = game::PoseStore_HandleToSlot(reinterpret_cast<const void *>(game::g_Table_00df7458), -1, owner);
    if (slot >= 0 && game::g_Table_00df744c::get()[game::g_Table_00df746c::get()[slot]] != 0) {
        const uint8_t *inv = inventory(owner);
        current = inv != nullptr ? u32(inv, kObject08) : 0;
        secondary = 0;
    } else {
        const uint8_t *inv = inventory(owner);
        uint32_t previous = 0;
        current = 0;
        if (inv != nullptr) {
            previous = u32(inv, kPrevPrimary);
            current = u32(inv, kPrimary);
        }
        if (current == 0) current = game::Inventory_PickNextPrimary(owner, 0, 1, previous);

        inv = inventory(self->owner);
        uint32_t primary = 0;
        if (inv != nullptr) {
            primary = u32(inv, kPrimary);
            holstered = u32(inv, kPrevPrimary);
        }
        if (holstered == 0) holstered = game::Inventory_PickNextPrimary(self->owner, 0, 0, primary);

        inv = inventory(self->owner);
        uint32_t previous_secondary = 0;
        secondary = 0;
        if (inv != nullptr) {
            previous_secondary = u32(inv, kPrevSecondary);
            secondary = u32(inv, kSecondary);
        }
        if (secondary == 0) secondary = game::Inventory_PickNextPrimary(self->owner, 1, 1, previous_secondary);
    }

    if (current != self->current) {
        self->dirty |= game::kReticleDirtyCurrent;
        self->current = current;
    }
    if (holstered != self->holstered) {
        self->dirty |= game::kReticleDirtyHolstered;
        self->holstered = holstered;
    }
    if (secondary != self->secondary) {
        self->dirty |= game::kReticleDirtySecondary;
        self->secondary = secondary;
    }

    // VR: a change of the current gun's hand-aim state is a change of what
    // the HUD shows of it.
    const bool hand_aimed = weapons::hand_aimed(current);
    if (self != g_aim_state_of || hand_aimed != g_hand_aimed) {
        if (self == g_aim_state_of) self->dirty |= game::kReticleDirtyCurrent;
        g_aim_state_of = self;
        g_hand_aimed = hand_aimed;
    }

    return (self->dirty & (game::kReticleDirtyCurrent | game::kReticleDirtyHolstered |
                           game::kReticleDirtySecondary)) != 0;
}

} // namespace mc2vr::reimpl
