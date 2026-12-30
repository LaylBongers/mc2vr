// GuiMgr_DrawViewWidgets — see draw_view_widgets.hpp.

#include "reimpl/gui/draw_view_widgets.hpp"

#include <windows.h>

#include "game/pg_primitive.hpp"
#include "game/render_shell.hpp"
#include "log.hpp"
#include "vr/gui_layers.hpp"

namespace mc2vr::reimpl {

namespace {

using game::Widget;

constexpr int kMaxFlash = 0x40, kMaxMinimaps = 8;

void begin_sort_group()
{
    game::LtiRenderer_BeginSortGroup(game::g_RenderShellPtrB::get());
}
void end_sort_group()
{
    game::LtiRenderer_EndSortGroup(game::g_RenderShellPtrB::get());
}

uint32_t u32(const Widget *w, uintptr_t off)
{
    return *reinterpret_cast<const uint32_t *>(reinterpret_cast<const uint8_t *>(w) + off);
}

// The walk's filter (0x0061975c..0x006197c4), in the original's order.
bool draws(Widget *w, uint32_t view)
{
    if (w->view != view) return false;
    if (!game::Widget_IsVisible(w)) return false;
    if (0.0f >= game::Widget_GetColor(w)[3]) return false;  // comiss/jae: NaN draws
    if (w->type == game::kWidgetContainer) return false;
    if (game::Widget_GetFlag21(w)) return false;
    if (w->skipDraw != 0) return false;
    if (w->asleep != 0) return false;
    return w->uId >= 0;
}

// The batching of consecutive widgets into sort groups (0x00619803..0x006199af):
// the walk's locals, in its initial state.
struct Batch {
    int32_t prevType = game::kWidgetImage;  // EBX
    uint32_t curKey = 0, prevKey = 0;       // [esp+0x1c], [esp+0x44]
    float prevAlpha = 1.0f;                 // [esp+0x40] (0x00b9b664)
    int32_t groupCount = 0;                 // [esp+0x18]
    float u[4] = {};                        // [esp+0x20]: x1, y1, x2, y2

    void add(Widget *w, void *screenInfo)
    {
        const int32_t lastType = prevType;
        int32_t type = w->type;
        if (type == game::kWidgetImage || type == game::kWidgetSprite || type == game::kWidgetText) {
            prevKey = curKey;
            if (type == game::kWidgetText) {
                curKey = u32(w, game::kWidgetFont);
            } else {
                curKey = u32(w, game::kWidgetTexture);
                if (type == game::kWidgetSprite) type = game::kWidgetImage;  // sprites batch as images
            }
        }
        prevType = type;

        bool same = false;
        if (type == lastType && curKey == prevKey &&
            (type == game::kWidgetText || prevAlpha == game::Widget_GetColor(w)[3])) {  // ucomiss: NaN breaks
            same = type != game::kWidgetMinimap;  // a minimap always breaks
        }
        if (!same) {
            // One widget of the same type in the open group that this one doesn't
            // overlap: no break (the material sort can't reorder them visibly).
            bool merged = false;
            if (groupCount == 1 && type == lastType) {
                const float *const r = game::Widget_GetPixelRect(w);
                const float x1 = r[0], y1 = r[1], x2 = r[2], y2 = r[3];
                if (x1 > u[2] || y1 > u[3] || u[0] > x2 || u[1] > y2) {
                    // The union, as the original computes it; overwritten below
                    // by this widget's rect (the count restarts at 1).
                    u[0] = x1 > u[0] ? u[0] : x1;
                    u[1] = y1 > u[1] ? u[1] : y1;
                    u[2] = u[2] > x2 ? u[2] : x2;
                    u[3] = u[3] > y2 ? u[3] : y2;
                    merged = true;
                }
            }
            if (!merged) {
                end_sort_group();
                begin_sort_group();
            }
            groupCount = 0;
        }
        groupCount++;
        game::Widget_Draw(w, screenInfo);
        prevAlpha = game::Widget_GetColor(w)[3];
        if (groupCount == 1) {
            const float *const r = game::Widget_GetPixelRect(w);
            u[0] = r[0];
            u[1] = r[1];
            u[2] = r[2];
            u[3] = r[3];
        }
    }
};

// ---- VR: widget render layers (vr/gui_layers.hpp) ----

constexpr int kMaxLayered = 128;  // per layer per call
constexpr int kMaxDepth = 32;     // parent chain guard

struct LayerList {
    Widget *widgets[kMaxLayered];
    int n;
    int32_t flash[kMaxFlash];
    int n_flash;
    int32_t minimaps[kMaxMinimaps];
    int n_minimaps;
    Widget *root;  // the tagged ancestor of the first widget
};

// The layer of w: its nearest tagged ancestor's (w included).
gui_layers::Layer layer_of(Widget *w, Widget **root)
{
    for (int depth = 0; w != nullptr && depth < kMaxDepth; depth++, w = w->parent) {
        const gui_layers::Layer layer = gui_layers::own_layer((uint32_t)w->uId, w);
        if (layer != gui_layers::kNone) {
            *root = w;
            return layer;
        }
    }
    return gui_layers::kNone;
}

bool layerable(int32_t type)
{
    return type == game::kWidgetImage || type == game::kWidgetText || type == game::kWidgetSprite ||
           type == game::kWidgetFlash || type == game::kWidgetMinimap;
}

void draw_deferred(game::GuiWidgetTable *table, const int32_t *uids, int n, void (*draw)(Widget *, void *),
                   void *arg)
{
    for (int i = 0; i < n; i++) {
        Widget *const w = game::widget_by_uid(table, uids[i]);
        if (w != nullptr) draw(w, arg);
    }
}

} // namespace

void GuiMgr_DrawViewWidgets(game::GuiWidgetTable *table, uint32_t view, void *screenInfo)
{
    if (table->drawCount == 0) return;

    int32_t flash[kMaxFlash];
    int32_t minimaps[kMaxMinimaps];
    for (int32_t &id : flash) id = -1;
    for (int32_t &id : minimaps) id = -1;
    int nFlash = 0, nMinimaps = 0;
    Batch batch;

    // VR: layered widgets are collected instead of drawn (only while layers
    // are active and some widget is tagged).
    const bool layering = gui_layers::active() && gui_layers::any_tags();
    static LayerList s_layers[gui_layers::kCount];  // build thread only
    if (layering) {
        for (LayerList &l : s_layers) {
            l.n = 0;
            l.n_flash = 0;
            l.n_minimaps = 0;
            l.root = nullptr;
        }
    }

    begin_sort_group();
    EnterCriticalSection(&table->cs);
    for (game::WidgetListNode *node = table->drawList.next; node->self != nullptr; node = node->next) {
        Widget *const w = node->self;
        if (!draws(w, view)) continue;

        if (layering) {
            Widget *root = nullptr;
            const gui_layers::Layer layer = layer_of(w, &root);
            if (layer != gui_layers::kNone) {
                if (layerable(w->type)) {
                    LayerList &l = s_layers[layer];
                    if (l.root == nullptr) {
                        l.root = root;
                    } else if (l.root != root) {
                        static bool logged = false;
                        if (!logged) {
                            logged = true;
                            MC2VR_LOG("gui_layers: layer %s has a second tagged root (uId %d; first uId %d): "
                                      "the first one's rect is used", gui_layers::layer_name(layer), root->uId,
                                      l.root->uId);
                        }
                    }
                    if (w->type == game::kWidgetFlash) {
                        if (l.n_flash < kMaxFlash) l.flash[l.n_flash++] = w->uId;
                    } else {
                        if (w->type == game::kWidgetMinimap && l.n_minimaps < kMaxMinimaps) {
                            l.minimaps[l.n_minimaps++] = w->uId;
                        }
                        if (l.n < kMaxLayered) {
                            l.widgets[l.n++] = w;
                        } else {
                            static bool logged = false;
                            if (!logged) {
                                logged = true;
                                MC2VR_LOG("gui_layers: layer %s has more than %d widgets; the rest aren't drawn",
                                          gui_layers::layer_name(layer), kMaxLayered);
                            }
                        }
                    }
                    continue;
                }
                static bool logged = false;
                if (!logged) {
                    logged = true;
                    MC2VR_LOG("gui_layers: widget uId %d (type %d) in layer %s draws as stock", w->uId, w->type,
                              gui_layers::layer_name(layer));
                }
            }
        }

        const int32_t uid = w->uId;
        if (w->type == game::kWidgetFlash && nFlash < kMaxFlash) {
            flash[nFlash++] = uid;
            continue;
        }
        if (w->type == game::kWidgetMinimap && nMinimaps < kMaxMinimaps) {
            minimaps[nMinimaps++] = uid;  // and drawn in the walk too
        }
        batch.add(w, screenInfo);
    }
    end_sort_group();

    draw_deferred(table, minimaps, nMinimaps, [](Widget *w, void *si) { game::MinimapWidget_DrawBorder(w, si); },
                  screenInfo);
    draw_deferred(table, flash, nFlash, [](Widget *w, void *) { game::Widget_Draw(w, nullptr); }, nullptr);
    draw_deferred(table, minimaps, nMinimaps, [](Widget *w, void *si) { game::Widget_Draw(w, si); }, screenInfo);

    // VR: each wanted layer's widgets in stock relative order (2D walk -> minimap
    // border -> Flash -> minimap blips), bracketed in one contiguous record range.
    if (layering) {
        for (int layer = gui_layers::kNone + 1; layer < gui_layers::kCount; layer++) {
            if (!gui_layers::layer_wanted((gui_layers::Layer)layer)) continue;
            const LayerList &l = s_layers[layer];
            if (l.n == 0 && l.n_flash == 0 && l.n_minimaps == 0) continue;
            const uint32_t first = game::g_PrimWriteCount::get();
            if (l.n > 0) {
                begin_sort_group();
                Batch lb;
                for (int i = 0; i < l.n; i++) lb.add(l.widgets[i], screenInfo);
                end_sort_group();
            }
            if (l.n_minimaps > 0) {
                begin_sort_group();
                draw_deferred(table, l.minimaps, l.n_minimaps,
                              [](Widget *w, void *si) { game::MinimapWidget_DrawBorder(w, si); }, screenInfo);
                end_sort_group();
            }
            if (l.n_flash > 0) {
                begin_sort_group();
                draw_deferred(table, l.flash, l.n_flash,
                              [](Widget *w, void *) { game::Widget_Draw(w, nullptr); }, nullptr);
                end_sort_group();
            }
            if (l.n_minimaps > 0) {
                begin_sort_group();
                draw_deferred(table, l.minimaps, l.n_minimaps,
                              [](Widget *w, void *si) { game::Widget_Draw(w, si); }, screenInfo);
                end_sort_group();
            }
            const uint32_t end = game::g_PrimWriteCount::get();
            const float *const r = game::Widget_GetPixelRect(l.root);
            gui_layers::on_layer_built((gui_layers::Layer)layer, first, end, gui_layers::Rect{r[0], r[1], r[2], r[3]},
                                       l.n_flash > 0 || l.n_minimaps > 0);
        }
    }
    LeaveCriticalSection(&table->cs);
}

} // namespace mc2vr::reimpl
