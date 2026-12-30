// Widget_CorrectForResolution — see widget_layout.hpp.

#include "reimpl/gui/widget_layout.hpp"

#include <cstddef>
#include <cstdint>

#include "game/render_shell.hpp"
#include "vr/hud.hpp"

namespace mc2vr::reimpl {

using namespace game;

static_assert(offsetof(RenderShell, views) + offsetof(ViewContext, vpW) == 0x28 &&
              offsetof(RenderShell, views) + offsetof(ViewContext, vpH) == 0x2c);

void Widget_CorrectForResolution(Widget *w)
{
    const int32_t view = static_cast<int32_t>(w->view);
    if (view < 0) {
        const float out[4] = {0.0f, 0.0f, 100.0f, 100.0f};
        Widget_SetRect(w, out);
        return;
    }

    const RenderShell *const shell = render_shell_b();
    float screen_w = static_cast<float>(shell->views[view].ctx.vpW);
    float screen_h = static_cast<float>(shell->views[view].ctx.vpH);
    const float ui_factor_h = shell->uiFactorH;
    if (hud::layout_16x9()) {
        screen_w = static_cast<float>(hud::kLayoutW);
        screen_h = static_cast<float>(hud::kLayoutH);
    }

    float ref_design[4];
    float ref_pixel[4];
    if (w->relativeToParent != 0 && w->parent != nullptr) {
        const float *const pd = Widget_GetDesignRect(w->parent);
        for (int i = 0; i < 4; i++) ref_design[i] = pd[i];
        const float *const pp = Widget_GetPixelRect(w->parent);
        for (int i = 0; i < 4; i++) ref_pixel[i] = pp[i];
    } else {
        ref_design[0] = 0.0f;
        ref_design[1] = 0.0f;
        ref_design[2] = 640.0f;
        ref_design[3] = 480.0f;
        ref_pixel[0] = 0.0f;
        ref_pixel[1] = 0.0f;
        ref_pixel[2] = screen_w;
        ref_pixel[3] = screen_h;
    }

    float x1 = w->designRect[0];
    float y1 = w->designRect[1];
    float x2 = w->designRect[2];
    float y2 = w->designRect[3];

    if (w->scaleMode == 0) {
        const float pos_scale_x = (ref_pixel[2] - ref_pixel[0]) / (ref_design[2] - ref_design[0]);
        const float pos_scale_y = (ref_pixel[3] - ref_pixel[1]) / (ref_design[3] - ref_design[1]);
        const float size_scale_y = screen_h * (1.0f / 480.0f);
        const float scaled_w = (x2 - x1) * ui_factor_h * size_scale_y;
        const float scaled_h = (y2 - y1) * size_scale_y;

        if (w->anchorH == 0) {
            if (w->scalePosition != 0) {
                x1 = (x1 - ref_design[0]) * pos_scale_x + ref_pixel[0];
            }
            x2 = scaled_w + x1;
        } else if (w->anchorH == 1) {
            if (w->scalePosition != 0) {
                x2 = screen_w - (((640.0f - x2) - (640.0f - ref_design[2])) * pos_scale_x + (screen_w - ref_pixel[2]));
            }
            x1 = x2 - scaled_w;
        } else if (w->anchorH == 2) {
            float cx = (x2 + x1) * 0.5f;
            if (w->scalePosition != 0) {
                cx = (cx - (ref_design[2] + ref_design[0]) * 0.5f) * pos_scale_x +
                     (ref_pixel[2] + ref_pixel[0]) * 0.5f;
            }
            const float half_w = scaled_w * 0.5f;
            x1 = cx - half_w;
            x2 = half_w + cx;
        }

        if (w->anchorV == 2) {
            float cy = (y2 + y1) * 0.5f;
            if (w->scalePosition != 0) {
                cy = (cy - (ref_design[1] + ref_design[3]) * 0.5f) * pos_scale_y +
                     (ref_pixel[1] + ref_pixel[3]) * 0.5f;
            }
            const float half_h = scaled_h * 0.5f;
            y1 = cy - half_h;
            y2 = half_h + cy;
        } else if (w->anchorV == 3) {
            if (w->scalePosition != 0) {
                y1 = (y1 - ref_design[1]) * pos_scale_y + ref_pixel[1];
            }
            y2 = scaled_h + y1;
        } else if (w->anchorV == 4) {
            if (w->scalePosition != 0) {
                y2 = screen_h - (((480.0f - y2) - (480.0f - ref_design[3])) * pos_scale_y + (screen_h - ref_pixel[3]));
            }
            y1 = y2 - scaled_h;
        }
    } else if (w->scaleMode == 2) {
        const float half_h = screen_h * 0.5f;
        const float half_box_h = (1.0f / ui_factor_h) * screen_w * 0.5625f * 0.5f;
        x1 = 0.0f;
        y1 = half_h - half_box_h;
        x2 = screen_w;
        y2 = half_box_h + half_h;
    } else if (w->scaleMode == 3) {
        const float half_w = screen_w * 0.5f;
        const float half_scaled_w = (ui_factor_h * screen_w) * 0.5f;
        x1 = half_w - half_scaled_w;
        if (x1 > 0.0f) x1 = 0.0f;

        const float half_h = screen_h * 0.5f;
        y1 = half_h - half_h;
        if (y1 > 0.0f) y1 = 0.0f;

        const float cand_x2 = half_scaled_w + half_w;
        x2 = (screen_w > cand_x2) ? screen_w : cand_x2;

        const float cand_y2 = half_h + half_h;
        y2 = (screen_h > cand_y2) ? screen_h : cand_y2;
    } else {
        x1 = 0.0f;
        y1 = 0.0f;
        x2 = screen_w;
        y2 = screen_h;
    }

    const float out[4] = {x1, y1, x2, y2};
    Widget_SetRect(w, out);
}

}  // namespace mc2vr::reimpl
