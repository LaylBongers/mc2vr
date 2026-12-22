// LuaHuman_DisableWeapons — see lua_disable_weapons.hpp.

#include "reimpl/weapons/lua_disable_weapons.hpp"

#include "game/player.hpp"
#include "game/weapons.hpp"
#include "vr/weapons.hpp"

namespace mc2vr::reimpl {

int LuaHuman_DisableWeapons(void *lua)
{
    // VR: the scene starts with the VR player's hand emptied.
    uint32_t human = 0;
    if (game::LuaArg_GetHandle(1, &lua, &human) != 0) weapons::on_weapons_disabled(human);
    return game::LuaHuman_SetWeaponsEnabled(lua, 0);
}

} // namespace mc2vr::reimpl
