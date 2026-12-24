// HumanPhysics_ApplyCommand's dispatch — see human_commands.hpp.

#include "reimpl/physics/human_commands.hpp"

#include "game/player.hpp"
#include "hooks/frame_tick.hpp"

namespace mc2vr::reimpl {

namespace {

// The VR player's human actor, the frame it was last seen (update thread).
uint8_t *g_player_actor = nullptr;
uint64_t g_player_actor_frame = 0;
constexpr uint64_t kStaleFrames = 2;

uint32_t player_human()
{
    const uint8_t *player = game::Player_GetByIndex(0);
    return player != nullptr ? *reinterpret_cast<const uint32_t *>(player + game::player::kHuman) : 0;
}

} // namespace

void HumanPhysics_ApplyCommand(uint8_t *actor, const game::CharCmd *cmd)
{
    if (actor != nullptr) {
        const uint32_t human = player_human();
        if (human != 0 && *reinterpret_cast<const uint32_t *>(actor + game::human_actor::kHandle) == human) {
            g_player_actor = actor;
            g_player_actor_frame = hooks::frame_count();
        }
    }
    if (cmd != nullptr && cmd->id == game::char_cmd::kSprintOff) {
        if (actor != nullptr) actor[game::human_actor::kSprint] = 0;
        return;
    }
    game::HumanPhysics_ApplyCommand(actor, cmd);
}

uint8_t *player_actor()
{
    if (g_player_actor == nullptr || hooks::frame_count() - g_player_actor_frame > kStaleFrames) return nullptr;
    const uint32_t human = player_human();
    if (human == 0 || *reinterpret_cast<const uint32_t *>(g_player_actor + game::human_actor::kHandle) != human) {
        return nullptr;
    }
    return g_player_actor;
}

bool player_sprinting()
{
    const uint8_t *actor = player_actor();
    return actor != nullptr && actor[game::human_actor::kSprint] != 0;
}

}  // namespace mc2vr::reimpl
