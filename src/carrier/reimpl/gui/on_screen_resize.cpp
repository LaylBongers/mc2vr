// GuiMgr_OnScreenResize — see on_screen_resize.hpp.

#include "reimpl/gui/on_screen_resize.hpp"

#include <cstddef>
#include <cstdint>

#include "game/gui.hpp"
#include "game/hud.hpp"
#include "game/render_shell.hpp"
#include "vr/hud.hpp"

namespace mc2vr::reimpl {

using namespace game;

static_assert(offsetof(RenderShell, views) + offsetof(ViewContext, vpX) == 0x20 &&
              offsetof(RenderShell, views) + offsetof(ViewContext, vpY) == 0x24 &&
              offsetof(RenderShell, views) + offsetof(ViewContext, vpW) == 0x28 &&
              offsetof(RenderShell, views) + offsetof(ViewContext, vpH) == 0x2c);

void GuiMgr_OnScreenResize(uint8_t *mgr)
{
    const RenderShell *const shell = render_shell_b();
    const ViewContext &view = shell->views[shell->curView].ctx;

    const int32_t x = view.vpX;
    const int32_t y = view.vpY;
    int32_t w = view.vpW;
    int32_t h = view.vpH;

    if (hud::layout_16x9()) {
        w = static_cast<int32_t>(hud::kLayoutW);
        h = static_cast<int32_t>(hud::kLayoutH);
    }

    const float fw = static_cast<float>(w);
    const float fh = static_cast<float>(h);
    auto *const info = *reinterpret_cast<GuiScreenInfo **>(mgr + kGuiMgrScreenInfo);
    if (fw == info->width && fh == info->height) {
        return;
    }

    auto *const evt = static_cast<GuiEvent *>(Mem_Alloc(0, 0, sizeof(GuiEvent), 1));
    if (evt == nullptr) {
        return;
    }
    evt->type = 8;
    evt->x04 = 0;
    evt->fields = nullptr;

    auto add_float = [evt](const char *name, float val) {
        auto *const field = reinterpret_cast<GuiEventField *>(GuiEvent_AddField(evt, name));
        field->floatVal = val;
        field->type = 1;
    };
    add_float("NewScreenWidth", fw);
    add_float("NewScreenHeight", fh);
    add_float("NewPixelWidth", 1.0f);
    add_float("NewPixelHeight", 1.0f);
    add_float("NewScreenPositionX", static_cast<float>(x));
    add_float("NewScreenPositionY", static_cast<float>(y));

    auto *const queue = *reinterpret_cast<GuiEventQueue **>(mgr + kGuiMgrEventQueue);
    auto *const node = static_cast<GuiEventQueueNode *>(Mem_Alloc(0, 0, sizeof(GuiEventQueueNode), 1));
    if (node != nullptr) {
        node->event = evt;
        node->next = nullptr;
        if (queue->head == nullptr) {
            queue->head = node;
        }
        if (queue->tail != nullptr) {
            queue->tail->next = node;
        }
        queue->count += 1;
        queue->tail = node;
    }

    auto *const info_out = *reinterpret_cast<GuiScreenInfo **>(mgr + kGuiMgrScreenInfo);
    info_out->width = fw;
    info_out->height = fh;
}

}  // namespace mc2vr::reimpl
