// MovieWidget_Draw — see movie_widget_draw.hpp.

#include "reimpl/gui/movie_widget_draw.hpp"

#include <cstdint>

#include "game/menu.hpp"
#include "vr/hud.hpp"

namespace mc2vr::reimpl {

using namespace game;

void MovieWidget_Draw(Widget *w, void *screenInfo)
{
    (void)screenInfo;
    const uint32_t handle =
        *reinterpret_cast<const uint32_t *>(reinterpret_cast<const uint8_t *>(w) + bink_slot::kWidgetHandle);
    if (handle == 0) return;

    uint8_t *const slot = Bink_FindSlot(handle);
    if (slot == nullptr || *reinterpret_cast<const int32_t *>(slot + bink_slot::kReady) != 1) return;

    if (hud::layout_16x9()) {
        const int32_t x = (int32_t)w->pixelRect[0];
        const int32_t y = (int32_t)w->pixelRect[1];
        const int32_t width = (int32_t)(w->pixelRect[2] - w->pixelRect[0]);
        const int32_t height = (int32_t)(w->pixelRect[3] - w->pixelRect[1]);
        if (width > 0 && height > 0) {
            auto *const rect = reinterpret_cast<int32_t *>(slot + bink_slot::kRect);
            rect[0] = x;
            rect[1] = y;
            rect[2] = width;
            rect[3] = height;
        }
    }

    Bink_DrawSlot(slot + 4);
}

}  // namespace mc2vr::reimpl
