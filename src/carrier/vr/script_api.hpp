// The Vr script module (docs/mod_scripts.md): VR state for the game's Lua
// scripts, registered like the game's own binding modules (Gui, Player, ...).
// Our script versions (assets/scripts/) call it; stock scripts never do.
//
//   Vr.IsHandAimed(uGun) -> bool   weapons::hand_aimed: shots with this gun
//                                  follow a tracked hand (the HMD in use, the
//                                  VR player on foot or holding it in a seat)
#pragma once

#include "game/lua.hpp"

namespace mc2vr::script_api {

// The script system's Lua state setup just finished (hooks/scripts.cpp; at
// boot and on each world reload, same lua_State): sets the global table Vr.
void on_lua_state_ready(game::LuaState *L);

} // namespace mc2vr::script_api
