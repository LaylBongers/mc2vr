// See interaction.hpp.

#include "hooks/interaction.hpp"

#include <cstdint>

#include "hooks/site.hpp"
#include "log.hpp"
#include "vr/interaction_game.hpp"

namespace mc2vr::hooks {

namespace {

// Player_FrameUpdate right after its prologue (EDI = player), ahead of its
// early exits (no character, the camera-slot checks): the stage runs on every
// player update. PlayerList_FrameUpdate updates every player slot each
// pipeline frame, and no pipeline path reaches the weapon system without it,
// so no frame needs a separate tick.
constexpr uintptr_t kSitePlayerUpdate = 0x006a071bu;

SafetyHookMid g_player_mid;

void player_midhook(safetyhook::Context &ctx)
{
    interaction::on_player_update(reinterpret_cast<uint8_t *>(ctx.edi));
}

} // namespace

void install_interaction()
{
    create_mid(g_player_mid, kSitePlayerUpdate, player_midhook,
               "interaction: Player_FrameUpdate after its prologue (the stage)");
    MC2VR_LOG("interaction: installed the stage MidHook (Player_FrameUpdate, ahead of its early exits)");
}

} // namespace mc2vr::hooks
