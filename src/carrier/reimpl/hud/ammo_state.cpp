// AmmoState_PollChanged / AmmoState_PublishVars — see ammo_state.hpp.

#include "reimpl/hud/ammo_state.hpp"

#include <windows.h>

#include <bit>
#include <new>

#include "game/weapons.hpp"
#include "log.hpp"
#include "reimpl/weapons/inventory_secondary.hpp"
#include "vr/weapons.hpp"

namespace mc2vr::reimpl {

namespace {

using namespace game;
namespace wpb = weapon_projectile_base;
namespace inv_ = runtime_inventory;

template <class T> T at(const uint8_t *p, uintptr_t off) { return *reinterpret_cast<const T *>(p + off); }

const uint8_t *find(uintptr_t store, uint32_t handle)
{
    return ComponentStore_FindData(reinterpret_cast<const void *>(store), handle);
}

const RuntimeWeapon *runtime_weapon(uint32_t gun)
{
    return reinterpret_cast<const RuntimeWeapon *>(find(g_Store_RuntimeWeapon, gun));
}

// The parent handle in g_Rel_RuntimePhysicalLink_ChildTable (the ride table), 0 = none.
uint32_t ride_row(uint32_t handle)
{
    const int index =
        PoseStore_HandleToSlot(reinterpret_cast<const void *>(g_Rel_RuntimePhysicalLink_ChildTable), -1, handle);
    return index >= 0 ? g_Rel_RuntimePhysicalLink_Parents::get()[g_Rel_RuntimePhysicalLink_ChildSlots::get()[index]]
                      : 0;
}

// The HUD's clip size of a gun (its WeaponProjectileBase); unchanged without one.
void read_clip_size(uint32_t gun, int32_t *clip)
{
    if (const uint8_t *base = find(g_Store_WeaponProjectileBase, gun)) {
        const int16_t reserve = at<int16_t>(base, wpb::kMaxReserve);
        if (reserve + at<int8_t>(base, wpb::kReserveBias) > 0) {
            *clip = at<uint16_t>(base, wpb::kMaxClip);
        } else {
            *clip = reserve;
        }
    }
}

int32_t ammo_scale(uint32_t gun)
{
    const uint8_t *base = find(g_Store_WeaponProjectileBase, gun);
    return base != nullptr ? at<int8_t>(base, wpb::kAmmoScale) : 1;
}

// The stock primary read (the on-foot path): values left at -1 where it
// doesn't set them.
struct GunAmmo {
    int32_t current = -1, stored = -1, clip = -1;
};

GunAmmo read_gun_ammo(uint32_t gun)
{
    GunAmmo a;
    if (const RuntimeWeapon *rw = runtime_weapon(gun)) {
        switch (rw->flags26 & 3) {
        case 0:
            a.current = rw->clip;
            a.stored = rw->reserve;
            read_clip_size(gun, &a.clip);
            break;
        case 1:  // thrown: the reserve is the count
            a.clip = 0;
            a.current = rw->reserve;
            a.stored = 0;
            break;
        case 2:
            a.clip = -1;
            a.current = 0;
            a.stored = 0;
            break;
        default:
            break;
        }
    }
    return a;
}

// ---- VR: per-hand data ----

using Hand = AmmoStateVr::Hand;
using PerHand = AmmoStateVr::PerHand;

PerHand read_per_hand(uint32_t owner)
{
    PerHand now{};
    uint32_t guns[2];
    now.applies = weapons::hud_hand_guns(owner, guns);
    for (int h = 0; h < 2 && now.applies; h++) {
        if (guns[h] == 0) continue;
        const GunAmmo a = read_gun_ammo(guns[h]);
        const int32_t scale = ammo_scale(guns[h]);
        now.hand[h] = {guns[h], scale * a.current, scale * a.stored, scale * a.clip};
    }
    return now;
}

AmmoStateVr *vr(AmmoState *self)
{
    auto *state = reinterpret_cast<AmmoStateVr *>(self);
    if (state->vr_magic != AmmoStateVr::kVrMagic) {
        fatal("hud ammo: publisher %p wasn't allocated by our AmmoState_Create", static_cast<void *>(self));
    }
    return state;
}

// Diagnostics: the factory's count, the publishes per-hand data caused, a 10 s report.
struct Window {
    unsigned created, hand_changes, hand_only_publishes;
};
Window g_window{};
unsigned g_created_total = 0, g_logged = 0;
ULONGLONG g_window_start = 0;

void report_window()
{
    const ULONGLONG now = GetTickCount64();
    if (g_window_start == 0) g_window_start = now;
    if (now - g_window_start < 10000) return;
    if (g_window.created != 0 || g_window.hand_changes != 0) {
        MC2VR_LOG("hud ammo: window created %u (total %u), per-hand changes %u, publishes caused only by them %u",
                  g_window.created, g_created_total, g_window.hand_changes, g_window.hand_only_publishes);
    }
    g_window = {};
    g_window_start = now;
}

// ---- the publish's pushes (the original's inline stack writes) ----

void push_key(LuaState *const *lua, const char *key)
{
    if (lua_checkstack(1, *lua) != 0) lua_pushstring(*lua, key);
}

void push_number(LuaState *const *lua, int32_t value)
{
    if (lua_checkstack(1, *lua) == 0) return;
    LuaState *L = *lua;
    L->top->value = std::bit_cast<uint32_t>(static_cast<float>(value));
    L->top->tt = kLuaNumber;
    L->top++;
}

// nil for a negative value (the explosives' "none").
void push_number_or_nil(LuaState *const *lua, int32_t value)
{
    if (value >= 0) {
        push_number(lua, value);
        return;
    }
    if (lua_checkstack(1, *lua) == 0) return;
    LuaState *L = *lua;
    L->top->tt = kLuaNil;
    L->top++;
}

void push_pair(LuaState *const *lua, const char *key, int32_t value)
{
    push_key(lua, key);
    push_number(lua, value);
}

} // namespace

void *AmmoState_Create()
{
    // The stock 0x48 bytes, then the VR members.
    auto *state = static_cast<AmmoStateVr *>(Mem_Alloc(0, 0, sizeof(AmmoStateVr), 1));
    if (state == nullptr) return nullptr;
    auto *p = reinterpret_cast<uint8_t *>(state);
    *reinterpret_cast<uint32_t *>(p + event_publisher::kX0c) = 0;
    *reinterpret_cast<uint16_t *>(p + event_publisher::kX18) = 0;
    *reinterpret_cast<uint32_t *>(p + event_publisher::kVtbl) = kVtbl_AmmoState;
    *reinterpret_cast<uint32_t *>(p + event_publisher::kX08) = 7;
    state->vr_magic = AmmoStateVr::kVrMagic;
    state->hands = {};
    g_window.created++;
    g_created_total++;
    return state;
}

bool AmmoState_PollChanged(AmmoState *self, uint32_t, uint32_t)
{
    const uint32_t owner = self->owner;
    int32_t current = -1, stored = -1, clip = -1;
    int32_t holstered_current = -1, holstered_stored = -1;
    int32_t explosives_current = -1, explosives_stored = -1;

    // The primary.
    const int slot = PoseStore_HandleToSlot(reinterpret_cast<const void *>(g_Rel_RiderLink_ChildTable), -1, owner);
    if (slot >= 0 && g_Rel_RiderLink_Parents::get()[g_Rel_RiderLink_ChildSlots::get()[slot]] != 0) {
        // An owner with a row: inventory +8, with the clips of the weapons
        // linked to it on its ride.
        const uint8_t *inv = find(g_Store_RuntimeInventory, owner);
        const uint32_t gun = inv != nullptr ? at<uint32_t>(inv, inv_::kObject08) : 0;
        const RuntimeWeapon *rw = gun != 0 ? runtime_weapon(gun) : nullptr;
        if (rw != nullptr) {
            current = rw->clip;
            stored = rw->reserve;
            self->ammo_scale = ammo_scale(gun);
            read_clip_size(gun, &clip);

            const uint32_t ride = ride_row(gun);
            RelationIter it{};
            RelationIter_Begin(ride, &it, reinterpret_cast<const void *>(g_Rel_RuntimePhysicalLink), 0, 1);
            while (it.index >= 0) {
                const uint32_t row = reinterpret_cast<const uint32_t *const *>(it.index_list + 0x14)[0][it.index];
                if (reinterpret_cast<const uint32_t *const *>(it.rel + 0x60)[0][row] == gun) {
                    const uint32_t key = reinterpret_cast<const uint32_t *const *>(it.rel + 0x6c)[0][row];
                    const auto *rel = reinterpret_cast<const void *>(g_Rel_WeaponCoupling);
                    for (auto *node = static_cast<const uint8_t *>(Relation_FindRecord(rel, key, ride)); node != nullptr;
                         node = static_cast<const uint8_t *>(Relation_FindRecord(rel, at<uint32_t>(node, 4), ride))) {
                        const uint32_t sub = FUN_004d54b0(reinterpret_cast<const void *>(g_Rel_RuntimePhysicalLink),
                                                          at<uint32_t>(node, 4), ride);
                        if (const RuntimeWeapon *sub_rw = runtime_weapon(sub)) current += sub_rw->clip;
                    }
                }
                RelationIter_Next(&it);
            }
            RelationIter_End(it);
        }
    } else {
        const uint8_t *inv = find(g_Store_RuntimeInventory, owner);
        uint32_t gun;
        if (inv != nullptr && at<uint32_t>(inv, inv_::kPrimary) != 0) {
            gun = at<uint32_t>(inv, inv_::kPrimary);
        } else {
            gun = Inventory_PickNextPrimary(owner, 0, 1, inv != nullptr ? at<uint32_t>(inv, inv_::kPrevPrimary) : 0);
        }
        if (gun != 0) {
            const GunAmmo a = read_gun_ammo(gun);
            current = a.current;
            stored = a.stored;
            clip = a.clip;
            self->ammo_scale = ammo_scale(gun);
            if (void *observer = g_KeyboardLcd::get()) {
                KeyboardLcd_ShowAmmo(observer, 0, gun, current, clip, stored);
            }
        }
    }

    // VR: read per-hand state once for both the explosive trigger count and
    // the per-hand gun comparison below.
    const PerHand hands = read_per_hand(self->owner);

    // The explosive (not while riding).
    {
        const uint8_t *inv = find(g_Store_RuntimeInventory, self->owner);
        uint32_t explosive;
        if (inv != nullptr && at<uint32_t>(inv, inv_::kSecondary) != 0) {
            explosive = at<uint32_t>(inv, inv_::kSecondary);
        } else {
            explosive =
                Inventory_PickNextPrimary(self->owner, 1, 1, inv != nullptr ? at<uint32_t>(inv, inv_::kPrevSecondary) : 0);
        }
        const uint32_t riding = ride_row(self->owner);
        if (explosive != 0 && riding == 0) {
            if (const RuntimeWeapon *rw = runtime_weapon(explosive)) {
                explosives_stored = rw->reserve;
                explosives_current = 0;
                if (void *observer = g_KeyboardLcd::get()) {
                    int32_t explosive_clip = 0;
                    switch (rw->flags26 & 3) {
                    case 0:
                        explosives_current = rw->clip;
                        if (const uint8_t *base = find(g_Store_WeaponProjectileBase, explosive)) {
                            const int16_t reserve = at<int16_t>(base, wpb::kMaxReserve);
                            explosive_clip = reserve > 0 ? at<uint16_t>(base, wpb::kMaxClip) : reserve;
                        }
                        break;
                    case 1:
                        explosive_clip = 0;
                        explosives_current = explosives_stored;
                        explosives_stored = 0;
                        break;
                    case 2:
                        explosive_clip = -1;
                        explosives_current = 0;
                        explosives_stored = 0;
                        break;
                    default:
                        break;
                    }
                    KeyboardLcd_ShowAmmo(observer, 1, explosive, explosives_current, explosive_clip, explosives_stored);
                }
                if (hands.applies && game::weapon_class(*rw) == game::WeaponClass::kTrigger) {
                    explosives_stored = reimpl::Secondary_TriggerTargets(self->owner, explosive);
                    explosives_current = 0;
                }
            }
        }
    }

    // The holstered primary.
    {
        const uint8_t *inv = find(g_Store_RuntimeInventory, self->owner);
        uint32_t holstered;
        if (inv != nullptr && at<uint32_t>(inv, inv_::kPrevPrimary) != 0) {
            holstered = at<uint32_t>(inv, inv_::kPrevPrimary);
        } else {
            holstered = Inventory_PickNextPrimary(self->owner, 0, 0, inv != nullptr ? at<uint32_t>(inv, inv_::kPrimary) : 0);
        }
        if (holstered != 0) {
            if (const RuntimeWeapon *rw = runtime_weapon(holstered)) {
                holstered_current = rw->clip;
                holstered_stored = rw->reserve;
            }
        }
    }

    // VR: per-hand data, compared with what this publisher last published
    // (also a change when only it changed).
    AmmoStateVr *state = vr(self);
    const bool hands_changed = !(hands == state->hands);
    if (hands_changed) {
        state->hands = hands;
        g_window.hand_changes++;
        if (g_logged < 40) {
            g_logged++;
            MC2VR_LOG("hud ammo: state %p per-hand %s, L gun %08x %d/%d clip %d, R gun %08x %d/%d clip %d",
                      static_cast<void *>(self), hands.applies ? "on" : "off", hands.hand[0].gun,
                      hands.hand[0].current, hands.hand[0].stored, hands.hand[0].clip, hands.hand[1].gun,
                      hands.hand[1].current, hands.hand[1].stored, hands.hand[1].clip);
        }
    }
    report_window();

    // The original compares the unscaled values with the stored scaled ones
    // (a scale other than 1 reports a change every poll).
    if (self->primary_current == current && self->primary_stored == stored && self->primary_clip_size == clip &&
        self->holstered_current == holstered_current && self->holstered_stored == holstered_stored &&
        self->explosives_current == explosives_current && self->explosives_stored == explosives_stored) {
        if (hands_changed) g_window.hand_only_publishes++;
        return hands_changed;
    }
    const int32_t scale = self->ammo_scale;
    self->primary_current = scale * current;
    self->primary_clip_size = scale * clip;
    self->primary_stored = scale * stored;
    self->holstered_current = holstered_current;
    self->holstered_stored = holstered_stored;
    self->explosives_current = explosives_current;
    self->explosives_stored = explosives_stored;
    return true;
}

void AmmoState_PublishVars(AmmoState *self, LuaState *const *lua, uint32_t)
{
    push_pair(lua, "PrimaryCurrentAmmo", self->primary_current);
    push_pair(lua, "PrimaryStoredAmmo", self->primary_stored);
    push_pair(lua, "PrimaryClipSize", self->primary_clip_size);
    push_key(lua, "ExplosivesCurrentAmmo");
    push_number_or_nil(lua, self->explosives_current);
    push_key(lua, "ExplosivesStoredAmmo");
    push_number_or_nil(lua, self->explosives_stored);
    push_pair(lua, "HolsteredPrimaryCurrentAmmo", self->holstered_current);
    push_pair(lua, "HolsteredPrimaryStoredAmmo", self->holstered_stored);

    // VR: each hand holding a gun, as this state's last poll read them.
    const AmmoStateVr *state = vr(self);
    if (state->hands.applies) {
        static constexpr const char *kKeys[2][3] = {
            {"LeftHandCurrentAmmo", "LeftHandStoredAmmo", "LeftHandClipSize"},
            {"RightHandCurrentAmmo", "RightHandStoredAmmo", "RightHandClipSize"},
        };
        for (int h = 0; h < 2; h++) {
            const Hand &hand = state->hands.hand[h];
            if (hand.gun == 0) continue;
            push_pair(lua, kKeys[h][0], hand.current);
            push_pair(lua, kKeys[h][1], hand.stored);
            push_pair(lua, kKeys[h][2], hand.clip);
        }
    }

    LuaStack_PackPairsIntoTable(lua, -1);
}

} // namespace mc2vr::reimpl
