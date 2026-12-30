// HudWeapons_PollChanged — see hud_weapons_poll.hpp.

#include "reimpl/hud/hud_weapons_poll.hpp"

#include <windows.h>

#include "game/weapons.hpp"
#include "log.hpp"
#include "reimpl/hud/reticle_state.hpp"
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

unsigned g_logged = 0, g_hand_changes = 0, g_aim_changes = 0;
ULONGLONG g_window_start = 0;

} // namespace

bool HudWeapons_PollChanged(game::ReticleState *self, uint32_t, uint32_t)
{
    self->dirty &= ~(game::kReticleDirtyCurrent | game::kReticleDirtyHolstered | game::kReticleDirtySecondary);
    const uint32_t owner = self->owner;
    uint32_t current, holstered = 0, secondary;

    const int slot =
        game::PoseStore_HandleToSlot(reinterpret_cast<const void *>(game::g_Rel_RiderLink_ChildTable), -1, owner);
    if (slot >= 0 && game::g_Rel_RiderLink_Parents::get()[game::g_Rel_RiderLink_ChildSlots::get()[slot]] != 0) {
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

    // VR: what the HUD shows of the current gun and the hands, compared with
    // this publisher's VR members like the stock fields above.
    ReticleStateVr *state = reticle_vr(self);
    const bool hand_aimed = weapons::hand_aimed(current);
    if (hand_aimed != state->hand_aimed) {
        self->dirty |= game::kReticleDirtyCurrent;
        state->hand_aimed = hand_aimed;
        g_aim_changes++;
    }
    uint32_t guns[2];
    const bool applies = weapons::hud_hand_guns(owner, guns);
    if (applies != state->hands_applies || guns[0] != state->hand_gun[0] || guns[1] != state->hand_gun[1]) {
        self->dirty |= game::kReticleDirtyCurrent;
        if (applies != state->hands_applies) self->dirty |= game::kReticleDirtySecondary;
        state->hands_applies = applies;
        state->hand_gun[0] = guns[0];
        state->hand_gun[1] = guns[1];
        g_hand_changes++;
        if (g_logged < 40) {
            g_logged++;
            MC2VR_LOG("hud weapons: state %p per-hand %s, L gun %08x, R gun %08x", static_cast<void *>(self),
                      applies ? "on" : "off", guns[0], guns[1]);
        }
    }
    const ULONGLONG now = GetTickCount64();
    if (g_window_start == 0) g_window_start = now;
    if (now - g_window_start >= 10000) {
        if (g_hand_changes != 0 || g_aim_changes != 0) {
            MC2VR_LOG("hud weapons: window per-hand changes %u, hand-aim changes %u (each re-publishes)",
                      g_hand_changes, g_aim_changes);
        }
        g_hand_changes = g_aim_changes = 0;
        g_window_start = now;
    }

    return (self->dirty & (game::kReticleDirtyCurrent | game::kReticleDirtyHolstered |
                           game::kReticleDirtySecondary)) != 0;
}

} // namespace mc2vr::reimpl
