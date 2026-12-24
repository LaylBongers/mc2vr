// Hooks for the game's script system (docs/mod_scripts.md).
#pragma once

namespace mc2vr::hooks {

// MidHook right after the script system's Lua state setup (FUN_005a1750's
// call of FUN_005a2c30 returns; ESI = the script system): registers the Vr
// script module (vr/script_api) after the game's own modules.
void install_scripts();

} // namespace mc2vr::hooks
