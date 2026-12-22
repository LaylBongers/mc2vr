// See weapons.hpp.

#include "hooks/weapons.hpp"

#include <cstdint>

#include "hooks/site.hpp"
#include "log.hpp"
#include "vr/weapons.hpp"

namespace mc2vr::hooks {

namespace {

constexpr uintptr_t kSitePlayerUpdate = 0x004c9811u;  // call Player_FrameUpdate
constexpr uintptr_t kSiteCameraFill = 0x004c993au;    // call CameraTable_FillLoop

SafetyHookMid g_player_mid, g_camera_mid;

void player_midhook(safetyhook::Context &) { weapons::on_before_player_update(); }
void camera_midhook(safetyhook::Context &) { weapons::on_before_attachments(); }

} // namespace

void install_weapons()
{
    create_mid(g_player_mid, kSitePlayerUpdate, player_midhook, "weapons: Player_FrameUpdate call site");
    create_mid(g_camera_mid, kSiteCameraFill, camera_midhook, "weapons: CameraTable_FillLoop call site");
    MC2VR_LOG("weapons: installed 2 MidHooks (grab/stow/draw before the player update, attachment queue)");
}

} // namespace mc2vr::hooks
