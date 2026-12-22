// VR interactions, the game side — see interaction_game.hpp: each frame's
// input from tracking and the tracked character, the provider list, and the
// prompt out through the game's context-action prompt.

#include "vr/interaction_game.hpp"

#include <cstdint>
#include <cstdio>

#include "game/player.hpp"
#include "game/weapons.hpp"
#include "hooks/frame_tick.hpp"
#include "vr/full_body.hpp"
#include "vr/interaction.hpp"
#include "vr/tracking.hpp"
#include "vr/weapons.hpp"

namespace mc2vr::interaction {

namespace {

using namespace game;

// The palm hardpoints the hands' world positions come from (index = hand).
constexpr uint32_t kPalm[kHands] = {human_hardpoint::kLeftPalm, human_hardpoint::kRightPalm};

// Fire held: the pad layer's "held" threshold (byte > 0x80), as the stock
// controller would read the trigger.
constexpr float kFireDown = 128.5f / 255.0f;

// The providers, in the order the core asks them (holds, suspensions, logs).
Provider *const *providers(int *n)
{
    static Provider *const list[] = {
        &weapons::interaction_provider(),
    };
    *n = static_cast<int>(sizeof list / sizeof list[0]);
    return list;
}

Prompt g_sent;  // the prompt last sent to the HUD

uint32_t human_of(const uint8_t *player)
{
    return player != nullptr ? *reinterpret_cast<const uint32_t *>(player + player::kHuman) : 0;
}

}  // namespace

void on_before_player_update()
{
    Frame f;
    f.number = hooks::frame_count();
    // The VR player (player 0's character) while its hands follow the controllers.
    const uint32_t human = human_of(Player_GetByIndex(0));
    f.active = human != 0 && human == full_body::tracked_character();
    if (f.active) {
        f.character = human;
        full_body::StageFrame sf;
        f.stage = full_body::stage_frame(&sf);
        if (f.stage) f.head = sf.head;
        for (int h = 0; h < kHands; h++) {
            Frame::Hand &hand = f.hand[h];
            alignas(16) float m[16];
            if (Object_GetHardpointWorldMatrix(human, kPalm[h], m) > 0) {
                hand.palm_ok = true;
                hand.palm = math::load3(&m[12]);
            }
            if (f.stage) hand.grip = sf.grip[h];
            hand.grab = tracking::action(tracking::Action::kGrab, h);
            hand.fire = tracking::action(tracking::Action::kFire, h);
            hand.fire_down = hand.fire > kFireDown;
        }
    }
    int n = 0;
    Provider *const *list = providers(&n);
    step(f, list, n);
}

bool on_context_action(const uint8_t *player, int *id, uint32_t *target, char *text, size_t text_size, bool *resend)
{
    *resend = false;
    const Result &r = result();
    const uint32_t human = human_of(player);
    if (human == 0 || !r.active || human != r.character) return false;
    // The game's own offer wins (enter vehicle, grapple...): the hands' prompt
    // only fills an empty slot. Re-sent when it comes back.
    const char *s = *id == 0 && !r.prompt.none()
                        ? r.prompt.provider->describe(Text::kPrompt, r.prompt.kind, r.prompt.target, text, text_size)
                        : nullptr;
    if (s == nullptr) {
        g_sent = Prompt{};
        return false;
    }
    if (s != text) snprintf(text, text_size, "%s", s);
    *id = context_action::kStowHvt;
    *target = r.prompt.target;
    if (!(r.prompt == g_sent)) {
        // Another prompt on the same target (an ammo add, then a draw of the
        // gun it went into) must still re-send: the store compares (id, target).
        g_sent = r.prompt;
        *resend = true;
    }
    return true;
}

} // namespace mc2vr::interaction
