// The player's input queries answered with the VR commands — see controls.hpp.

#include "hooks/controls.hpp"

#include <algorithm>

#include "vr/controls.hpp"

namespace mc2vr::hooks {

namespace {

constexpr int kNoNegative = 0x1a;  // Input_GetAxis's "no negative side" id, always enabled

// The original's gate: the binding has a pad and enables the id.
bool enabled(const game::InputBinding *b, int id)
{
    return b->pad != nullptr && (id == kNoNegative || ((b->mask >> id) & 1) != 0);
}

} // namespace

float OnFoot_MoveAxis(game::InputBinding *binding, int id_pos, int id_neg)
{
    float v = game::Input_GetAxis(binding, id_pos, id_neg);
    if (controls::is_vr_player(binding) && enabled(binding, id_pos) && enabled(binding, id_neg)) {
        v = std::clamp(v + controls::move_axis(id_pos, id_neg), -1.0f, 1.0f);
    }
    return v;
}

bool Button_WasPressed(game::InputBinding *binding, int id)
{
    if (game::Input_WasPressed(binding, id)) return true;
    return controls::is_vr_player(binding) && enabled(binding, id) && controls::button_pressed(id);
}

bool Button_WasReleased(game::InputBinding *binding, int id)
{
    if (game::Input_WasReleased(binding, id)) return true;
    return controls::is_vr_player(binding) && enabled(binding, id) && controls::button_released(id);
}

bool Button_IsDown(game::InputBinding *binding, int id)
{
    if (game::thunk_Input_IsDown(binding, id)) return true;
    return controls::is_vr_player(binding) && enabled(binding, id) && controls::button_down(id);
}

} // namespace mc2vr::hooks
