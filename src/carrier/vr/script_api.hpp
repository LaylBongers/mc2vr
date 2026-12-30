// The Vr script module (docs/mod_scripts.md): VR state for the game's Lua
// scripts, registered like the game's own binding modules (Gui, Player, ...).
// Our script versions (assets/scripts/) call it; stock scripts never do.
//
//   Vr.IsHandAimed(uGun) -> bool   weapons::hand_aimed: shots with this gun
//                                  follow a tracked hand (the HMD in use, the
//                                  VR player on foot or holding it in a seat)
//   Vr.SetWidgetLayer, Vr.IsActive: HUD widget layers (vr/gui_layers) and HMD
//                                  active state (render_size::hmd_in_use)
//   Vr.SetSupportList(tEntries)    array of {name, icon, designator, reason}
//   Vr.SupportActivated(nHand, bOk, sReason)
//                                  MrxVrSupport (assets/scripts/) and the
//                                  support slot (vr/support_slot,
//                                  docs/support_slot.md)
//
// The other direction, the engine's way: call_module (Script_CallModuleFunction,
// synchronous on the game thread, as Player_FrameUpdate calls scripts).
#pragma once

#include "game/lua.hpp"

namespace mc2vr::script_api {

// The script system's Lua state setup just finished (hooks/scripts.cpp; at
// boot and on each world reload, same lua_State): sets the global table Vr
// and resets world-scoped script consumers.
void on_lua_state_ready(game::LuaState *L);

// A typed argument for call_module (number or C string).
struct CallArg {
    enum class Kind : uint8_t { kNumber, kString };
    Kind kind;
    float number = 0.0f;
    const char *string = nullptr;

    static CallArg num(float v) { return CallArg{Kind::kNumber, v, nullptr}; }
    static CallArg str(const char *s) { return CallArg{Kind::kString, 0.0f, s != nullptr ? s : ""}; }
};

// Module.Func(args...) by name, the engine's channel for telling a script
// module something (docs/reverse_engineering/script_calls.md): resets the
// by-name call state's stack (as Script_PrepareCallState /
// Script_ResetCallStack do), pushes the arguments and runs
// Script_CallModuleFunction synchronously (bDeferrable = 0, as
// Player_FrameUpdate does). Game thread, only after the script state exists,
// never from inside a Lua binding call. Failures are always logged; pass
// log_success = false for frequent state-sync calls. False = not called (no
// state yet, the module not loaded, no such function).
bool call_module(const char *module, const char *function, const float *args, int nargs);
bool call_module(const char *module, const char *function, const CallArg *args, int nargs, bool log_success = true);

} // namespace mc2vr::script_api
