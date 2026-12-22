// LuaHuman_GetAllWeapons — see lua_get_all_weapons.hpp.

#include "reimpl/weapons/lua_get_all_weapons.hpp"

#include <cstring>

#include "debug/weapon_census.hpp"
#include "game/lua.hpp"
#include "game/player.hpp"
#include "game/weapons.hpp"
#include "vr/weapons.hpp"

namespace mc2vr::reimpl {

namespace {

using namespace game;

constexpr int kPerKind = 6;               // the pushes cover 6 primaries, then 6 secondaries
constexpr int kListed = 2 * kPerKind;     // the two lists are one 12-slot block in the original's frame

// The original's inline push: lua_checkstack(L, 1) inlined (the 0x800 limit,
// luaD_reallocstack when one slot doesn't fit, ci->top raised), then the
// handle as light userdata (0: nil). 0 when the stack is full.
int push_handle(LuaState *L, uint32_t handle)
{
    if ((L->top - L->base) + 1 > kLuaMaxCStack) return 0;
    if (reinterpret_cast<char *>(L->stack_last) - reinterpret_cast<char *>(L->top) <=
        static_cast<int>(sizeof(LuaValue))) {
        const int n = L->stacksize;
        luaD_reallocstack(L, n >= 1 ? n + n : n + 1);
    }
    if (L->ci->top < L->top + 1) L->ci->top = L->top + 1;
    if (handle == 0) {
        L->top->tt = kLuaNil;
    } else {
        L->top->value = handle;
        L->top->tt = kLuaLightUserdata;
    }
    L->top++;
    return 1;
}

}  // namespace

int LuaHuman_GetAllWeapons(void *lua)
{
    auto *L = static_cast<LuaState *>(lua);
    uint32_t human = 0;
    if (1 > static_cast<int>(L->top - L->base) || LuaArg_GetHandle(1, &lua, &human) == 0) {
        // No human: returns nil.
        if (lua_checkstack(1, L) == 0) return 0;
        L->top->tt = kLuaNil;
        L->top++;
        return 1;
    }
    uint8_t skip_temporary = 0;
    if (LuaArg_GetBool(2, &lua, &skip_temporary) <= 0) skip_temporary = 0;

    int in_hand[2] = {-1, -1};      // primary, secondary: index of the in-hand weapon in its list
    uint32_t listed[kListed] = {};  // primaries [0, 6), secondaries [6, 12)
    RelationIter it{};
    RelationIter_Begin(human, &it, reinterpret_cast<const void *>(g_Rel_RuntimeEquipmentLink), 0, 1);
    while (it.index >= 0) {
        const uint32_t weapon = RelationIter_Child(it);
        const uint8_t *link = RelationIter_Record(it);
        if (link != nullptr && !((link[equipment_link::kFlags] & equipment_link::kTemporary) != 0 && skip_temporary)) {
            const uint8_t *equipment =
                ComponentStore_FindData(reinterpret_cast<const void *>(g_Store_Equipment), weapon);
            if (equipment != nullptr) {
                const bool primary = *reinterpret_cast<const uint32_t *>(equipment) == 0;
                // The first empty slot of its list; the original's search runs on past the list's end.
                int i = primary ? 0 : kPerKind;
                while (i < kListed && listed[i] != 0) i++;
                if (i < kListed) {
                    listed[i] = weapon;
                    if ((link[equipment_link::kFlags] & equipment_link::kInHand) != 0) {
                        in_hand[primary ? 0 : 1] = i - (primary ? 0 : kPerKind);
                    }
                }
            }
        }
        RelationIter_Next(&it);
    }

    uint32_t *const primaries = listed;
    uint32_t *const secondaries = listed + kPerKind;
    uint32_t stock[kListed];
    memcpy(stock, listed, sizeof(stock));
    const int stock_in_hand = in_hand[0];
    // VR: the VR player's primaries in slot order (the save keeps the shoulders).
    const bool vr = weapons::on_list_primaries(human, primaries, kPerKind, &in_hand[0]);

    int count = 0;
    // The in-hand primary first (index 0 is first already).
    if (in_hand[0] > 0) {
        uint32_t *const slot = &primaries[in_hand[0]];
        const uint32_t weapon = *slot;
        int pushed = lua_checkstack(1, L);
        if (pushed != 0) {
            if (weapon == 0) {
                L->top->tt = kLuaNil;
            } else {
                L->top->value = weapon;
                L->top->tt = kLuaLightUserdata;
            }
            L->top++;
            pushed = 1;
        }
        count = pushed;
        *slot = 0;
    }
    for (int i = 0; i < kPerKind; i++) {
        if (primaries[i] != 0) count += push_handle(L, primaries[i]);
    }
    // The secondaries likewise (the in-hand push inline here).
    if (in_hand[1] > 0) {
        uint32_t *const slot = &secondaries[in_hand[1]];
        count += push_handle(L, *slot);
        *slot = 0;
    }
    for (int i = 0; i < kPerKind; i++) {
        if (secondaries[i] != 0) count += push_handle(L, secondaries[i]);
    }
    weapon_census::on_get_all_weapons(L, human, skip_temporary != 0, stock, stock_in_hand, vr, L->top - count, count);
    LuaStack_PackIntoTable(count, &lua);
    RelationIter_End(it);
    return 1;
}

}  // namespace mc2vr::reimpl
