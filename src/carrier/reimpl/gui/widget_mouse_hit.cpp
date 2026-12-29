// Widget_CheckMouseHit — see widget_mouse_hit.hpp.

#include "reimpl/gui/widget_mouse_hit.hpp"

#include "game/menu.hpp"
#include "game/render_shell.hpp"
#include "vr/ui_pointer.hpp"

namespace mc2vr::reimpl {

using namespace game;

void Widget_CheckMouseHit(Widget *w, void *screenInfo)
{
    (void)screenInfo;
    if (w == nullptr || w->skipDraw != 0 || w->highlightable == 0) return;
    if (g_UiMouseEnabled::get() == 0 && !ui_pointer::active()) return;

    const float *const pr = Widget_GetPixelRect(w);
    const float x1 = pr[0];
    const float y1 = pr[1];
    float x2 = pr[2];
    float y2 = pr[3];

    if (x2 <= x1 || y2 <= y1) {
        const RenderShell *const shell = render_shell_b();
        float ui_scale = 1.0f;
        float ui_factor_h = 1.0f;
        if (shell != nullptr) {
            const uint32_t v = w->view < 3 ? w->view : 0;
            ui_scale = shell->views[v].ctx.uiScale;
            ui_factor_h = shell->uiFactorH;
        }
        if (x2 <= x1) x2 = x1 + Widget_GetWidth(w) * ui_scale * ui_factor_h;
        if (y2 <= y1) y2 = y1 + Widget_GetHeight(w) * ui_scale;
    }

    const float mx = (float)g_MousePosX::get();
    const float my = (float)g_MousePosY::get();
    if (mx > x1 && mx < x2 && my > y1 && my < y2) {
        w->highlighted = 1;
        g_HoveredWidgetId::set(w->uId);
    } else {
        w->highlighted = 0;
    }
}

}  // namespace mc2vr::reimpl
