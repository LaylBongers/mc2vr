// Player_SetContextAction — see context_action.hpp.

#include "reimpl/player/context_action.hpp"

#include <cstdio>

#include "game/player.hpp"
#include "game/weapons.hpp"
#include "vr/interaction_game.hpp"
#include "vr/weapons.hpp"

namespace mc2vr::reimpl {

using namespace game;

namespace {

constexpr int kVehicleExit = 15, kScriptText = 16, kGrapple = 1, kClimbVehicle = 13;
constexpr size_t kText = 0x100;  // the original's 255 characters + its terminator write

}  // namespace

void Player_SetContextAction(uint8_t *player, uint32_t target, int id)
{
    // VR: no vanilla weapon pickup (the hands grab instead); the hands'
    // interaction prompt, with its own text, fills the slot when the game
    // offers nothing else.
    weapons::on_context_offer(player, &id, &target);
    char vr_text[kText];
    bool resend = false;
    const bool vr = interaction::on_context_action(player, &id, &target, vr_text, sizeof vr_text, &resend);

    int32_t &cur_id = *reinterpret_cast<int32_t *>(player + player::kActionId);
    uint32_t &cur_target = *reinterpret_cast<uint32_t *>(player + player::kActionTarget);
    if (cur_id == id && cur_target == target && !resend) return;
    void *const callback = g_ContextActionMessage::get();
    const uint32_t handle = *reinterpret_cast<const uint32_t *>(player + player::kScriptHandle);
    if (cur_id != 0) ContextActionMessage_Remove(callback, handle, cur_id);
    cur_id = id;
    cur_target = target;
    if (id == 0) return;
    if (vr) {
        ContextActionMessage_Send(vr_text, callback, handle, cur_id);
        return;
    }
    const int text_id = id;

    const bool grapple_neutral = *(player + player::kGrappleArmed) == 0;
    char text[kText], name_text[kText];
    const char *msg = nullptr;
    bool named = false;
    if (id == kScriptText) {
        msg = reinterpret_cast<const char *>(player + player::kActionText16);
        named = true;
    } else if (target != 0) {
        const bool vehicle = ContextAction_IsVehicle(text_id);
        if (vehicle || text_id == kVehicleExit || text_id == context_action::kPickupWeapon) {
            uint32_t subject = target;
            if (vehicle) subject = FUN_0069b720(target, *reinterpret_cast<const uint32_t *>(player + player::kHuman));
            const auto *rec =
                reinterpret_cast<const uint32_t *>(ComponentStore_FindData(reinterpret_cast<const void *>(g_Store_DisplayName), subject));
            if (rec != nullptr && *rec != 0) {
                named = true;
                const uint32_t name = *rec;
                msg = text;
                if (text_id == kClimbVehicle) {
                    snprintf(text, kText, "%s", g_ContextActionNameText::at(kClimbVehicle));
                } else if (text_id == kGrapple) {
                    if (grapple_neutral) {
                        snprintf(name_text, kText, g_ContextActionNameText::at(kGrapple), name);
                        snprintf(text, kText, "%s%s", "[neut]", name_text);
                    } else {
                        text[0] = '\0';
                    }
                } else {
                    snprintf(text, kText, g_ContextActionNameText::at(text_id), name);
                }
            }
        }
    }
    if (!named) {
        if (text_id == kGrapple) {
            if (grapple_neutral) {
                snprintf(text, kText, "%s%s", "[neut]", g_ContextActionText::at(kGrapple));
                msg = text;
            }
        } else {
            msg = g_ContextActionText::at(text_id);
        }
    }
    ContextActionMessage_Send(msg, callback, handle, cur_id);
}

} // namespace mc2vr::reimpl
