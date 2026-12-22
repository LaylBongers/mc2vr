// See weapons.hpp.

#include "hooks/weapons.hpp"

#include <cstdint>

#include "hooks/site.hpp"
#include "log.hpp"
#include "vr/interaction_game.hpp"
#include "vr/weapons.hpp"

namespace mc2vr::hooks {

namespace {

constexpr uintptr_t kSitePlayerUpdate = 0x004c9811u;  // call Player_FrameUpdate
constexpr uintptr_t kSiteCameraFill = 0x004c993au;    // call CameraTable_FillLoop
// call Player_SetCinematicMode (thunk 0x006a2250; EAX = player, [esp] =
// bEnable): its two callers, LuaPlayer_SetCinematicMode and the network
// mirror of player 0's cinematic mode. The function itself is reached only
// through a lazily patched SecuROM slot (never hooked), so its entry is
// prefixed at its plaintext call sites.
constexpr uintptr_t kSiteCinematicLua = 0x005dc039u;
constexpr uintptr_t kSiteCinematicNet = 0x006baffau;

SafetyHookMid g_player_mid, g_camera_mid, g_cinematic_lua_mid, g_cinematic_net_mid;

void player_midhook(safetyhook::Context &) { interaction::on_before_player_update(); }
void camera_midhook(safetyhook::Context &) { weapons::on_before_attachments(); }

void cinematic(safetyhook::Context &ctx, const char *site)
{
    const bool enable = *reinterpret_cast<const uint8_t *>(ctx.esp) != 0;
    weapons::on_cinematic_mode(reinterpret_cast<const uint8_t *>(ctx.eax), enable, site);
}
void cinematic_lua_midhook(safetyhook::Context &ctx) { cinematic(ctx, "Lua"); }
void cinematic_net_midhook(safetyhook::Context &ctx) { cinematic(ctx, "network mirror"); }

} // namespace

void install_weapons()
{
    create_mid(g_player_mid, kSitePlayerUpdate, player_midhook, "weapons: Player_FrameUpdate call site");
    create_mid(g_camera_mid, kSiteCameraFill, camera_midhook, "weapons: CameraTable_FillLoop call site");
    create_mid(g_cinematic_lua_mid, kSiteCinematicLua, cinematic_lua_midhook,
               "weapons: Player_SetCinematicMode call site (Lua)");
    create_mid(g_cinematic_net_mid, kSiteCinematicNet, cinematic_net_midhook,
               "weapons: Player_SetCinematicMode call site (network)");
    MC2VR_LOG("weapons: installed 4 MidHooks (the VR interactions before the player update, attachment queue, cinematic "
              "mode entry x2)");
}

} // namespace mc2vr::hooks
