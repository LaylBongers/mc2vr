// See script_api.hpp.

#include "vr/script_api.hpp"

#include "game/player.hpp"
#include "log.hpp"
#include "vr/weapons.hpp"

namespace mc2vr::script_api {

namespace {

// Lua C functions get LUA_MINSTACK free slots: pushing one result needs no check.
void push_boolean(game::LuaState *L, bool b)
{
    L->top->value = b ? 1 : 0;
    L->top->tt = game::kLuaBoolean;
    L->top++;
}

// Vr.IsHandAimed(uGun): a gun handle (light userdata, as the engine's
// uNewCurrentGunGuid); nil or a non-handle reads as no gun.
int Vr_IsHandAimed(game::LuaState *L)
{
    uint32_t gun = 0;
    if (game::LuaArg_GetHandle(1, reinterpret_cast<void *const *>(&L), &gun) == 0) gun = 0;
    const bool aimed = weapons::hand_aimed(gun);
    static int logged = 0;
    if (logged < 20) {
        logged++;
        MC2VR_LOG("script_api: Vr.IsHandAimed(%08x) -> %d", gun, aimed ? 1 : 0);
    }
    push_boolean(L, aimed);
    return 1;
}

struct Entry {
    const char *name;
    game::LuaCFunction fn;
};
constexpr Entry kVr[] = {
    {"IsHandAimed", &Vr_IsHandAimed},
};

} // namespace

void on_lua_state_ready(game::LuaState *L)
{
    game::lua_createtable(L, 0, (int)(sizeof(kVr) / sizeof(kVr[0])));
    for (const Entry &e : kVr) {
        game::lua_pushcclosure(L, 0, e.fn);
        game::lua_setfield(L, -2, e.name);
    }
    game::lua_setfield(L, game::kLuaGlobalsIndex, "Vr");
    MC2VR_LOG("script_api: registered the Vr module (%u functions) in lua_State %p",
              (unsigned)(sizeof(kVr) / sizeof(kVr[0])), (void *)L);
}

} // namespace mc2vr::script_api
