// See scripts.hpp.

#include "hooks/scripts.hpp"

#include "game/addresses.h"
#include "game/lua.hpp"
#include "hooks/site.hpp"
#include "vr/script_api.hpp"

namespace mc2vr::hooks {

namespace {

SafetyHookMid g_state_ready_mid;

void lua_state_ready(safetyhook::Context &ctx)
{
    auto *const system = reinterpret_cast<uint8_t *>(ctx.esi);
    script_api::on_lua_state_ready(*reinterpret_cast<game::LuaState **>(system + game::kScriptSystemLuaState));
}

} // namespace

void install_scripts()
{
    create_mid(g_state_ready_mid, MC2_LUA_STATE_READY, lua_state_ready, "script system Lua state ready (Vr module)");
}

} // namespace mc2vr::hooks
