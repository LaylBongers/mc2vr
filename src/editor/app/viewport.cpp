#include "editor/app/viewport.hpp"

#include <epoxy/gl.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "editor/app/component.hpp"
#include "editor/app/gobject_util.hpp"
#include "editor/model/camera.hpp"
#include "editor/model/gizmo.hpp"
#include "editor/model/pick.hpp"
#include "editor/render/renderer.hpp"

using namespace mc2vr::editor;
namespace g = mc2vr::editor::gobj;

namespace {

// What the pointer drag in progress does.
enum class Drag {
    None,
    Pending,     // primary button down off the gizmo: a click (select) unless it moves (orbit / pan)
    Orbit,
    Pan,
    Gizmo,       // a gizmo drag: previews, commits on release
    Cancelled,   // Escape (or a commit) ended it: ignore the rest of the drag
};

constexpr float CLICK_SLOP = 4.f;   // logical px a click may move

struct ViewportImpl {
    Document *doc = nullptr;
    GtkWidget *gl = nullptr, *status = nullptr, *selection = nullptr;
    Renderer renderer;
    OrbitCamera camera;
    Gizmo gizmo;
    GizmoPart hover = GizmoPart::None;
    std::shared_ptr<const View> view;   // the document's view shown (status, framing)
    std::shared_ptr<const View> uploaded;   // what the renderer has (null: nothing yet)
    int width = 0, height = 0;          // the GL area's framebuffer (device pixels, from "resize")
    std::string framed_label;
    std::string status_text;
    bool gl_ok = false;
    bool textured = true;               // the materials' textures, else grey
    bool framed_selection = false;      // the last frame was of the selection (the next: the model)
    std::vector<float> overlay;
    // the pointer drag
    GtkGesture *drag_gesture = nullptr;
    Drag drag = Drag::None;
    double press_x = 0, press_y = 0;
    float last_dx = 0, last_dy = 0;
    std::string drag_hardpoint;
    Vec3d drag_offset{}, drag_rotation{};   // the values last previewed (the offset as authored)
    Vec3d drag_offset0{};                   // the authored offset at the drag's start
    double drag_scale = 1.0;                // model units per authored offset unit (Document::hardpoint_scale)
};

enum { PROP_0, PROP_GIZMO_MODE, PROP_GIZMO_SPACE, PROP_TEXTURED, N_PROPS };
GParamSpec *props[N_PROPS];
guint frame_signal;

}  // namespace

struct _Mc2vrViewport {
    GtkWidget parent_instance;
    ViewportImpl *d;
};

static void viewport_component_init(Mc2vrComponentInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(Mc2vrViewport, mc2vr_viewport, GTK_TYPE_WIDGET,
                              G_IMPLEMENT_INTERFACE(MC2VR_TYPE_COMPONENT, viewport_component_init))

namespace {

void viewport_status(Mc2vrViewport *self);
void selection_status(Mc2vrViewport *self);

float logical_width(ViewportImpl &d) { return float(std::max(1, gtk_widget_get_width(d.gl))); }
float logical_height(ViewportImpl &d) { return float(std::max(1, gtk_widget_get_height(d.gl))); }

void redraw(ViewportImpl &d)
{
    gtk_gl_area_queue_render(GTK_GL_AREA(d.gl));
}

// Takes the document's view (built here, lazily: only a mapped viewport asks), outside the frame
// (the status label's size may change); the frame uploads it.
void sync_view(Mc2vrViewport *self)
{
    ViewportImpl &d = *self->d;
    auto v = d.doc->view();
    if (v == d.view)
        return;
    d.view = v;
    // a new target is framed; edits of the same target keep the camera
    if (v->label != d.framed_label && v->error.empty()) {
        d.camera.frame(v->mesh->bbox);
        d.framed_label = v->label;
    }
    viewport_status(self);
}

// the status line, from the view shown
void viewport_status(Mc2vrViewport *self)
{
    ViewportImpl &d = *self->d;
    const View *v = d.view.get();
    if (!v)
        d.status_text.clear();
    else if (!v->error.empty())
        d.status_text = v->label.empty() ? v->error : v->label + ": " + v->error;
    else
        d.status_text = v->label + ": " + std::to_string(v->mesh->indices.size() / 3) + " triangles, " +
                        std::to_string(v->nodes.size()) + " nodes" +
                        (v->mesh->skipped_slots ? ", " + std::to_string(v->mesh->skipped_slots) + " mesh slots not decoded"
                                                : std::string());
    gtk_label_set_text(GTK_LABEL(d.status), d.status_text.c_str());
    selection_status(self);
}

// The selected hardpoint editable here: placed on the gizmo (else the gizmo hidden).
void update_gizmo(ViewportImpl &d)
{
    if (d.drag == Drag::Gizmo && d.view) {   // follows the dragged hardpoint's preview
        if (int i = d.view->node_of(d.drag_hardpoint); i >= 0)
            d.gizmo.place(d.view->nodes[std::size_t(i)].rest);
        return;
    }
    const std::string &sel = d.doc->selected_node();
    int i = d.view && d.view->error.empty() && d.doc->editable() && d.doc->hardpoint(sel) ? d.view->node_of(sel) : -1;
    if (i >= 0)
        d.gizmo.place(d.view->nodes[std::size_t(i)].rest);
    else
        d.gizmo.clear();
}

// "HP_VR_BeltSecondary · x, y, z"
void selection_status(Mc2vrViewport *self)
{
    ViewportImpl &d = *self->d;
    const std::string &sel = d.doc->selected_node();
    int i = d.view ? d.view->node_named(sel) : -1;
    std::string text;
    if (i >= 0) {
        const auto &m = d.view->nodes[std::size_t(i)].rest;
        char pos[96];
        std::snprintf(pos, sizeof pos, " · %.4f, %.4f, %.4f", m[12], m[13], m[14]);
        text = sel + pos;
    }
    gtk_label_set_text(GTK_LABEL(d.selection), text.c_str());
    gtk_widget_set_visible(d.selection, !text.empty());
}

void on_realize(GtkGLArea *area, Mc2vrViewport *self)
{
    gtk_gl_area_make_current(area);
    if (GError *err = gtk_gl_area_get_error(area)) {
        mc2vr_component_message(MC2VR_COMPONENT(self), (std::string("OpenGL: ") + err->message).c_str());
        return;
    }
    try {
        self->d->renderer.init();
        self->d->gl_ok = true;
    } catch (const std::exception &e) {
        mc2vr_component_message(MC2VR_COMPONENT(self), (std::string("OpenGL: ") + e.what()).c_str());
    }
}

void on_unrealize(GtkGLArea *area, Mc2vrViewport *self)
{
    gtk_gl_area_make_current(area);
    if (self->d->gl_ok)
        self->d->renderer.shutdown();
    self->d->gl_ok = false;
    self->d->uploaded.reset();   // a new context uploads again
}

void on_resize(GtkGLArea *, int width, int height, Mc2vrViewport *self)
{
    self->d->width = width;
    self->d->height = height;
}

gboolean on_render(GtkGLArea *, GdkGLContext *, Mc2vrViewport *self)
{
    ViewportImpl &d = *self->d;
    int width = d.width, height = d.height;
    if (width <= 0 || height <= 0) {   // no "resize" yet: what GtkGLArea set up
        GLint vp[4] = {0, 0, 0, 0};
        glGetIntegerv(GL_VIEWPORT, vp);
        width = vp[2];
        height = vp[3];
    }
    if (!d.gl_ok) {
        glClearColor(0.3f, 0.1f, 0.1f, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        return TRUE;
    }
    if (!d.view)
        sync_view(self);
    if (d.view != d.uploaded) {
        d.renderer.set_view(*d.view);   // the mesh only if it changed
        d.uploaded = d.view;
    }
    update_gizmo(d);
    d.overlay.clear();
    d.gizmo.geometry(d.camera, logical_width(d), logical_height(d), d.hover, d.overlay);
    d.renderer.draw(width, height, d.camera, d.view->node_named(d.doc->selected_node()), d.overlay, d.textured);
    g_signal_emit(self, frame_signal, 0, width, height);
    return TRUE;
}

// ---- picking and the gizmo drag ----------------------------------------------------------------

void pick_at(Mc2vrViewport *self, double x, double y)
{
    ViewportImpl &d = *self->d;
    if (!d.view || !d.view->error.empty())
        return;
    Pick p = pick_node(*d.view, d.camera, logical_width(d), logical_height(d), float(x), float(y));
    if (p.node < 0) {
        // a shown attachment selects the hardpoint it hangs on; empty space keeps the selection
        int a = pick_attachment(*d.view, d.camera, logical_width(d), logical_height(d), float(x), float(y));
        if (a >= 0)
            d.doc->select_node(d.view->attachments[std::size_t(a)].hardpoint);
        return;
    }
    std::string name = d.view->node_names[std::size_t(p.node)];
    if (p.hardpoint)
        for (std::size_t k = 0; k < d.view->hardpoints.size(); k++)
            if (d.view->hardpoints[k] == p.node)
                name = d.view->hardpoint_names[k];
    d.doc->select_node(name);
}

// Ends a gizmo drag: its last values into the layer (one edit, one undo step), or (cancel) the
// view back to the start.
void finish_gizmo(Mc2vrViewport *self, bool commit)
{
    ViewportImpl &d = *self->d;
    if (d.drag != Drag::Gizmo)
        return;
    d.drag = Drag::Cancelled;
    std::string name = std::move(d.drag_hardpoint);
    d.drag_hardpoint.clear();
    Vec3d off0 = d.drag_offset0, rot0 = d.gizmo.start_rotation();
    d.gizmo.end();
    bool moved = d.drag_offset != off0 || d.drag_rotation != rot0;
    if (!moved)
        return redraw(d);
    if (!commit) {
        d.doc->preview_hardpoint(name, off0, rot0);
        return;
    }
    try {
        d.doc->set_hardpoint(name, d.drag_offset, d.drag_rotation);
    } catch (const std::exception &e) {
        d.doc->preview_hardpoint(name, off0, rot0);
        mc2vr_component_message(MC2VR_COMPONENT(self), e.what());
    }
}

void on_drag_begin(GtkGestureDrag *gd, double x, double y, Mc2vrViewport *self)
{
    ViewportImpl &d = *self->d;
    gtk_widget_grab_focus(d.gl);   // keys (W / E / X / F, Escape); a spin button being typed in commits
    d.press_x = x;
    d.press_y = y;
    d.last_dx = d.last_dy = 0;
    guint button = gtk_gesture_single_get_current_button(GTK_GESTURE_SINGLE(gd));
    GdkModifierType mods = gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(gd));
    bool shift = mods & GDK_SHIFT_MASK, alt = mods & GDK_ALT_MASK;
    d.drag = Drag::None;
    if (button == GDK_BUTTON_PRIMARY && !alt) {
        update_gizmo(d);
        GizmoPart part = d.gizmo.hit(d.camera, logical_width(d), logical_height(d), float(x), float(y));
        const std::string &sel = d.doc->selected_node();
        std::optional<Hardpoint> hp = part != GizmoPart::None ? d.doc->hardpoint(sel) : std::nullopt;
        // the gizmo works in model units: a scaled rigid model's offsets scale with its mesh
        const double scale = d.doc->hardpoint_scale();
        Vec3d model_off{};
        if (hp)
            for (std::size_t k = 0; k < 3; k++)
                model_off[k] = hp->offset[k] * scale;
        if (hp && d.gizmo.begin(part, d.camera, logical_width(d), logical_height(d), float(x), float(y), model_off,
                                 hp->rotation)) {
            d.drag = Drag::Gizmo;
            d.drag_hardpoint = sel;
            d.drag_scale = scale;
            d.drag_offset0 = hp->offset;
            d.drag_offset = hp->offset;
            d.drag_rotation = hp->rotation;
            d.hover = part;
            redraw(d);
            return;
        }
        d.drag = Drag::Pending;
    } else if (button == GDK_BUTTON_MIDDLE || button == GDK_BUTTON_PRIMARY) {
        d.drag = shift ? Drag::Pan : Drag::Orbit;
    } else if (button == GDK_BUTTON_SECONDARY) {
        d.drag = Drag::Pan;
    }
}

void on_drag_update(GtkGestureDrag *gd, double dx, double dy, Mc2vrViewport *self)
{
    ViewportImpl &d = *self->d;
    float ddx = float(dx) - d.last_dx, ddy = float(dy) - d.last_dy;
    d.last_dx = float(dx);
    d.last_dy = float(dy);
    GdkModifierType mods = gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(gd));
    switch (d.drag) {
    case Drag::Gizmo: {
        Vec3d off, rot;
        d.gizmo.drag(d.camera, logical_width(d), logical_height(d), float(d.press_x + dx), float(d.press_y + dy),
                     mods & GDK_CONTROL_MASK, off, rot);
        if (d.drag_scale != 1.0)   // back to authored units, 0.1 mm
            for (double &x : off)
                x = std::round(x / d.drag_scale * 1e4) / 1e4;
        if (off != d.drag_offset || rot != d.drag_rotation) {
            d.drag_offset = off;
            d.drag_rotation = rot;
            d.doc->preview_hardpoint(d.drag_hardpoint, off, rot);   // a Preview change redraws
        }
        return;
    }
    case Drag::Pending:
        if (std::hypot(dx, dy) < CLICK_SLOP)
            return;
        d.drag = mods & GDK_SHIFT_MASK ? Drag::Pan : Drag::Orbit;
        ddx = float(dx);
        ddy = float(dy);
        [[fallthrough]];
    case Drag::Orbit:
    case Drag::Pan:
        if (d.drag == Drag::Orbit)
            d.camera.orbit(ddx, ddy);
        else
            d.camera.pan(ddx, ddy, int(logical_height(d)));
        redraw(d);
        return;
    default:
        return;
    }
}

void on_drag_end(GtkGestureDrag *, double, double, Mc2vrViewport *self)
{
    ViewportImpl &d = *self->d;
    if (d.drag == Drag::Gizmo)
        finish_gizmo(self, true);
    else if (d.drag == Drag::Pending)
        pick_at(self, d.press_x, d.press_y);
    d.drag = Drag::None;
}

void on_drag_cancel(GtkGesture *, GdkEventSequence *, Mc2vrViewport *self)
{
    finish_gizmo(self, false);
}

gboolean on_key(GtkEventControllerKey *, guint keyval, guint, GdkModifierType, Mc2vrViewport *self)
{
    if (keyval == GDK_KEY_Escape && self->d->drag == Drag::Gizmo) {
        finish_gizmo(self, false);
        return TRUE;
    }
    return FALSE;
}

void on_motion(GtkEventControllerMotion *, double x, double y, Mc2vrViewport *self)
{
    ViewportImpl &d = *self->d;
    if (d.drag != Drag::None)
        return;
    update_gizmo(d);
    GizmoPart part = d.gizmo.hit(d.camera, logical_width(d), logical_height(d), float(x), float(y));
    if (part == d.hover)
        return;
    d.hover = part;
    gtk_widget_set_cursor_from_name(d.gl, part != GizmoPart::None ? "pointer" : nullptr);
    redraw(d);
}

void on_leave(GtkEventControllerMotion *, Mc2vrViewport *self)
{
    ViewportImpl &d = *self->d;
    if (d.drag == Drag::None && d.hover != GizmoPart::None) {
        d.hover = GizmoPart::None;
        gtk_widget_set_cursor_from_name(d.gl, nullptr);
        redraw(d);
    }
}

gboolean on_scroll(GtkEventControllerScroll *, double, double dy, Mc2vrViewport *self)
{
    self->d->camera.zoom(float(-dy));
    redraw(*self->d);
    return TRUE;
}

GtkWidget *toggle(const char *text, const char *action, const char *tooltip)
{
    GtkWidget *b = gtk_toggle_button_new_with_label(text);
    gtk_actionable_set_detailed_action_name(GTK_ACTIONABLE(b), action);
    gtk_widget_set_tooltip_text(b, tooltip);
    gtk_widget_set_focus_on_click(b, FALSE);
    return b;
}

// Exclusive options: toggle buttons in one group (one active, like radio buttons), joined by the
// theme's `linked` look.
GtkWidget *linked_group(std::initializer_list<GtkWidget *> buttons)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(box, "linked");
    GtkWidget *first = nullptr;
    for (GtkWidget *b : buttons) {
        if (first)
            gtk_toggle_button_set_group(GTK_TOGGLE_BUTTON(b), GTK_TOGGLE_BUTTON(first));
        else
            first = b;
        gtk_box_append(GTK_BOX(box), b);
    }
    return box;
}

// An overlay toolbar part over a corner of the GL area.
GtkWidget *corner(GtkWidget *w, GtkAlign halign)
{
    gtk_widget_set_halign(w, halign);
    gtk_widget_set_valign(w, GTK_ALIGN_START);
    gtk_widget_set_margin_start(w, 6);
    gtk_widget_set_margin_end(w, 6);
    gtk_widget_set_margin_top(w, 6);
    return w;
}

}  // namespace

static void mc2vr_viewport_init(Mc2vrViewport *self)
{
    self->d = new ViewportImpl;
    ViewportImpl &d = *self->d;
    d.gl = gtk_gl_area_new();
    gtk_gl_area_set_required_version(GTK_GL_AREA(d.gl), 3, 3);
    gtk_gl_area_set_allowed_apis(GTK_GL_AREA(d.gl), GDK_GL_API_GL);   // desktop GL: the shaders are 330 core
    gtk_gl_area_set_has_depth_buffer(GTK_GL_AREA(d.gl), TRUE);
    gtk_widget_set_hexpand(d.gl, TRUE);
    gtk_widget_set_vexpand(d.gl, TRUE);
    gtk_widget_set_size_request(d.gl, 400, 300);
    gtk_widget_set_focusable(d.gl, TRUE);
    g_signal_connect(d.gl, "realize", G_CALLBACK(on_realize), self);
    g_signal_connect(d.gl, "unrealize", G_CALLBACK(on_unrealize), self);
    g_signal_connect(d.gl, "render", G_CALLBACK(on_render), self);
    g_signal_connect(d.gl, "resize", G_CALLBACK(on_resize), self);
    d.drag_gesture = gtk_gesture_drag_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(d.drag_gesture), 0);   // any button
    g_signal_connect(d.drag_gesture, "drag-begin", G_CALLBACK(on_drag_begin), self);
    g_signal_connect(d.drag_gesture, "drag-update", G_CALLBACK(on_drag_update), self);
    g_signal_connect(d.drag_gesture, "drag-end", G_CALLBACK(on_drag_end), self);
    g_signal_connect(d.drag_gesture, "cancel", G_CALLBACK(on_drag_cancel), self);
    gtk_widget_add_controller(d.gl, GTK_EVENT_CONTROLLER(d.drag_gesture));
    GtkEventController *motion = gtk_event_controller_motion_new();
    g_signal_connect(motion, "motion", G_CALLBACK(on_motion), self);
    g_signal_connect(motion, "leave", G_CALLBACK(on_leave), self);
    gtk_widget_add_controller(d.gl, motion);
    GtkEventController *keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(on_key), self);
    gtk_widget_add_controller(d.gl, keys);
    GtkEventController *scroll = gtk_event_controller_scroll_new(GTK_EVENT_CONTROLLER_SCROLL_VERTICAL);
    g_signal_connect(scroll, "scroll", G_CALLBACK(on_scroll), self);
    gtk_widget_add_controller(d.gl, scroll);

    // the toolbar over the GL area: the gizmo's mode and space (exclusive groups) top left, Frame
    // top right (two overlays: the GL area between them stays clickable)
    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_append(GTK_BOX(bar), linked_group({toggle("Move", "viewport.gizmo-mode::translate", "Move (W)"),
                                               toggle("Rotate", "viewport.gizmo-mode::rotate", "Rotate (E)")}));
    gtk_box_append(GTK_BOX(bar), linked_group({toggle("Model", "viewport.gizmo-space::model", "Model axes (X)"),
                                               toggle("Local", "viewport.gizmo-space::local", "Hardpoint axes (X)")}));
    GtkWidget *textures = gtk_toggle_button_new();
    gtk_button_set_icon_name(GTK_BUTTON(textures), "image-x-generic-symbolic");
    gtk_widget_set_tooltip_text(textures, "Textures (T)");
    gtk_accessible_update_property(GTK_ACCESSIBLE(textures), GTK_ACCESSIBLE_PROPERTY_LABEL, "Textures", -1);
    gtk_actionable_set_action_name(GTK_ACTIONABLE(textures), "viewport.textured");
    gtk_widget_set_focus_on_click(textures, FALSE);
    gtk_box_append(GTK_BOX(bar), textures);
    GtkWidget *frame = g::icon_button("zoom-fit-best-symbolic", "Frame (F)");
    gtk_actionable_set_action_name(GTK_ACTIONABLE(frame), "viewport.frame");
    gtk_widget_set_focus_on_click(frame, FALSE);
    GtkWidget *overlay = gtk_overlay_new();
    gtk_overlay_set_child(GTK_OVERLAY(overlay), d.gl);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), corner(bar, GTK_ALIGN_START));
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), corner(frame, GTK_ALIGN_END));

    d.status = g::label("");
    gtk_label_set_ellipsize(GTK_LABEL(d.status), PANGO_ELLIPSIZE_END);
    gtk_widget_set_margin_start(d.status, 6);
    gtk_widget_set_margin_bottom(d.status, 4);
    d.selection = g::label("");
    gtk_label_set_ellipsize(GTK_LABEL(d.selection), PANGO_ELLIPSIZE_END);
    gtk_label_set_selectable(GTK_LABEL(d.selection), TRUE);
    gtk_widget_set_margin_start(d.selection, 6);
    gtk_widget_set_visible(d.selection, FALSE);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_box_append(GTK_BOX(box), overlay);
    GtkWidget *hint = g::label("Click: select · Drag: orbit · Shift / right drag: pan · Wheel: zoom · W / E: move / rotate · "
                               "X: axes · T: textures · F: frame · Ctrl: snap · Esc: cancel",
                               "dim-label");
    gtk_label_set_wrap(GTK_LABEL(hint), TRUE);
    gtk_widget_set_margin_start(hint, 6);
    gtk_box_append(GTK_BOX(box), hint);
    gtk_box_append(GTK_BOX(box), d.selection);
    gtk_box_append(GTK_BOX(box), d.status);
    g::set_child(GTK_WIDGET(self), box);
}

static void mc2vr_viewport_dispose(GObject *obj)
{
    g::clear_children(GTK_WIDGET(obj));
    G_OBJECT_CLASS(mc2vr_viewport_parent_class)->dispose(obj);
}

static void mc2vr_viewport_finalize(GObject *obj)
{
    delete MC2VR_VIEWPORT(obj)->d;
    G_OBJECT_CLASS(mc2vr_viewport_parent_class)->finalize(obj);
}

static void mc2vr_viewport_map(GtkWidget *widget)
{
    GTK_WIDGET_CLASS(mc2vr_viewport_parent_class)->map(widget);
    sync_view(MC2VR_VIEWPORT(widget));
}

static void mc2vr_viewport_get_property(GObject *obj, guint id, GValue *value, GParamSpec *pspec)
{
    ViewportImpl &d = *MC2VR_VIEWPORT(obj)->d;
    switch (id) {
    case PROP_GIZMO_MODE: g_value_set_string(value, d.gizmo.mode == GizmoMode::Rotate ? "rotate" : "translate"); break;
    case PROP_GIZMO_SPACE: g_value_set_string(value, d.gizmo.space == GizmoSpace::Local ? "local" : "model"); break;
    case PROP_TEXTURED: g_value_set_boolean(value, d.textured); break;
    default: G_OBJECT_WARN_INVALID_PROPERTY_ID(obj, id, pspec);
    }
}

static void mc2vr_viewport_set_property(GObject *obj, guint id, const GValue *value, GParamSpec *pspec)
{
    ViewportImpl &d = *MC2VR_VIEWPORT(obj)->d;
    if (id == PROP_TEXTURED) {
        bool on = g_value_get_boolean(value);
        if (on == d.textured)
            return;
        d.textured = on;
        g_object_notify_by_pspec(obj, pspec);
        return redraw(d);
    }
    const char *s = g_value_get_string(value);
    std::string v = s ? s : "";
    switch (id) {
    case PROP_GIZMO_MODE: {
        GizmoMode m = v == "rotate" ? GizmoMode::Rotate : GizmoMode::Translate;
        if (m == d.gizmo.mode || d.gizmo.dragging())
            return;
        d.gizmo.mode = m;
        break;
    }
    case PROP_GIZMO_SPACE: {
        GizmoSpace sp = v == "local" ? GizmoSpace::Local : GizmoSpace::Model;
        if (sp == d.gizmo.space || d.gizmo.dragging())
            return;
        d.gizmo.space = sp;
        break;
    }
    default: G_OBJECT_WARN_INVALID_PROPERTY_ID(obj, id, pspec); return;
    }
    d.hover = GizmoPart::None;
    g_object_notify_by_pspec(obj, pspec);
    redraw(d);
}

static void mc2vr_viewport_class_init(Mc2vrViewportClass *klass)
{
    GObjectClass *oc = G_OBJECT_CLASS(klass);
    GtkWidgetClass *wc = GTK_WIDGET_CLASS(klass);
    wc->map = mc2vr_viewport_map;
    oc->dispose = mc2vr_viewport_dispose;
    oc->finalize = mc2vr_viewport_finalize;
    oc->get_property = mc2vr_viewport_get_property;
    oc->set_property = mc2vr_viewport_set_property;
    props[PROP_GIZMO_MODE] = g_param_spec_string("gizmo-mode", nullptr, nullptr, "translate",
                                                 GParamFlags(G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS));
    props[PROP_GIZMO_SPACE] = g_param_spec_string("gizmo-space", nullptr, nullptr, "model",
                                                  GParamFlags(G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS));
    props[PROP_TEXTURED] = g_param_spec_boolean("textured", nullptr, nullptr, TRUE,
                                                GParamFlags(G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS));
    g_object_class_install_properties(oc, N_PROPS, props);
    gtk_widget_class_set_layout_manager_type(wc, GTK_TYPE_BIN_LAYOUT);
    gtk_widget_class_set_css_name(wc, "mc2vr-viewport");
    frame_signal = g_signal_new("frame-rendered", MC2VR_TYPE_VIEWPORT, G_SIGNAL_RUN_LAST, 0, nullptr, nullptr,
                                         nullptr, G_TYPE_NONE, 2, G_TYPE_INT, G_TYPE_INT);
    gtk_widget_class_install_property_action(wc, "viewport.gizmo-mode", "gizmo-mode");
    gtk_widget_class_install_property_action(wc, "viewport.gizmo-space", "gizmo-space");
    gtk_widget_class_install_property_action(wc, "viewport.textured", "textured");
    gtk_widget_class_install_action(wc, "viewport.toggle-space", nullptr, [](GtkWidget *w, const char *, GVariant *) {
        auto *self = MC2VR_VIEWPORT(w);
        g_object_set(self, "gizmo-space", self->d->gizmo.space == GizmoSpace::Local ? "model" : "local", nullptr);
    });
    gtk_widget_class_install_action(wc, "viewport.frame", nullptr,
                                    [](GtkWidget *w, const char *, GVariant *) { mc2vr_viewport_frame(MC2VR_VIEWPORT(w)); });
    gtk_widget_class_add_binding_action(wc, GDK_KEY_w, GdkModifierType(0), "viewport.gizmo-mode", "s", "translate");
    gtk_widget_class_add_binding_action(wc, GDK_KEY_e, GdkModifierType(0), "viewport.gizmo-mode", "s", "rotate");
    gtk_widget_class_add_binding_action(wc, GDK_KEY_x, GdkModifierType(0), "viewport.toggle-space", nullptr);
    gtk_widget_class_add_binding_action(wc, GDK_KEY_f, GdkModifierType(0), "viewport.frame", nullptr);
    gtk_widget_class_add_binding_action(wc, GDK_KEY_t, GdkModifierType(0), "viewport.textured", nullptr);
}

GtkWidget *mc2vr_viewport_new(Document *doc)
{
    auto *self = MC2VR_VIEWPORT(g_object_new(MC2VR_TYPE_VIEWPORT, nullptr));
    self->d->doc = doc;
    return GTK_WIDGET(self);
}

// any change: a new view (content, preview) is taken, a selection redraws
static void viewport_refresh(Mc2vrComponent *component, Mc2vrChange change)
{
    auto *self = MC2VR_VIEWPORT(component);
    if (change & MC2VR_CHANGE_SELECTION)
        self->d->framed_selection = false;   // F frames the new selection first
    if (gtk_widget_get_mapped(GTK_WIDGET(self)))
        sync_view(self);
    selection_status(self);
    redraw(*self->d);
}

static void viewport_component_init(Mc2vrComponentInterface *iface)
{
    iface->refresh = viewport_refresh;
    // a gizmo drag in progress is committed (save, undo, closing): the rest of it is ignored
    iface->commit = [](Mc2vrComponent *c) { finish_gizmo(MC2VR_VIEWPORT(c), true); };
}

void mc2vr_viewport_frame(Mc2vrViewport *self)
{
    ViewportImpl &d = *self->d;
    if (!d.view || !d.view->error.empty())
        return redraw(d);
    const auto &b = d.view->mesh->bbox;
    int i = d.view->node_named(d.doc->selected_node());
    if (i >= 0 && !d.framed_selection) {
        // a box around the selected node, a tenth of the model's size (10 cm .. 1 m)
        double diag = std::sqrt((b[3] - b[0]) * (b[3] - b[0]) + (b[4] - b[1]) * (b[4] - b[1]) + (b[5] - b[2]) * (b[5] - b[2]));
        double r = std::clamp(diag * 0.1, 0.1, 1.0);
        const auto &m = d.view->nodes[std::size_t(i)].rest;
        d.camera.frame({m[12] - r, m[13] - r, m[14] - r, m[12] + r, m[13] + r, m[14] + r});
        d.framed_selection = true;
    } else {
        d.camera.frame(b);
        d.framed_selection = false;
    }
    redraw(d);
}

const char *mc2vr_viewport_get_status(Mc2vrViewport *self)
{
    return self->d->status_text.c_str();
}
