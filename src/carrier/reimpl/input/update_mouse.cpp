// Input_UpdateMouse — see update_mouse.hpp.

#include "reimpl/input/update_mouse.hpp"

#include <cstdint>

#include "game/hud.hpp"
#include "game/menu.hpp"
#include "vr/ui_stage.hpp"

namespace mc2vr::reimpl {

using namespace game;

namespace {

void post_mouse_move(float dt)
{
    uint8_t *const mgr = g_GuiMgr::get();
    if (mgr == nullptr || mgr[4] == 0 || mgr[0x0c] != 0) return;
    uint32_t *const queue = *reinterpret_cast<uint32_t **>(mgr + 0x5c);
    if (queue == nullptr || static_cast<int32_t>(queue[2]) > 0x40) return;

    auto *const ev = static_cast<uint32_t *>(Mem_PoolAlloc(0, 0, 0x0c, 1));
    if (ev == nullptr) return;
    ev[0] = 0;
    ev[1] = 0;
    ev[2] = 0;

    GuiEvent_SetString(ev, "EventType", "OnMouseMove");
    uint8_t *const field = GuiEvent_AddField(ev, "nDelta");
    *reinterpret_cast<float *>(field + 0x94) = dt;
    *reinterpret_cast<uint32_t *>(field + 0x30) = 1;
    GuiMgr_QueueLuaEvent(queue, ev);
}

}  // namespace

void Input_UpdateMouse(float dt)
{
    auto *const mouse = reinterpret_cast<uint8_t *>(mouse_input::kStaticBase);
    mouse[mouse_input::kFrameFlag] = 0;
    MouseDevice_Poll(mouse + mouse_input::kDevice);

    const bool vr_moved = ui_stage::on_mouse_poll();

    bool phys_moved = false;
    auto *const mode = reinterpret_cast<int32_t *>(mouse + mouse_input::kMode);
    if (*mode != 0) {
        if (--(*mode) == 0) {
            *reinterpret_cast<int32_t *>(mouse + mouse_input::kCursorVisible) = 0;
        } else {
            const int32_t dx = *reinterpret_cast<const int32_t *>(mouse + mouse_input::kDeltaX);
            int32_t dy = *reinterpret_cast<const int32_t *>(mouse + mouse_input::kDeltaY);
            if (*reinterpret_cast<const int32_t *>(mouse + mouse_input::kInvertY) == 0) dy = -dy;
            phys_moved = (dx != 0 || dy != 0);
        }
    }

    if (phys_moved || vr_moved) {
        post_mouse_move(dt);
    }
}

}  // namespace mc2vr::reimpl
