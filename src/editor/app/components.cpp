#include "editor/app/components.hpp"

#include <epoxy/gl.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <map>
#include <string>
#include <vector>

#include "editor/app/gobject_util.hpp"
#include "editor/render/renderer.hpp"

using namespace mc2vr::editor;
namespace g = mc2vr::editor::gobj;

namespace {

const char *origin_class(Origin o)
{
    switch (o) {
    case Origin::Stock: return "origin-stock";
    case Origin::Parent: return "origin-parent";
    case Origin::Fragment: return "origin-fragment";
    case Origin::ThisLayer: return "origin-this";
    }
    return "origin-stock";
}

std::string join_path(const KeyPath &p)
{
    std::string out;
    for (const std::string &s : p)
        out += (out.empty() ? "" : ".") + s;
    return out;
}

std::string lower(std::string s)
{
    for (char &c : s)
        c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

GtkWidget *flat_button(const char *icon, const char *text, const char *tip)
{
    GtkWidget *b = icon ? gtk_button_new_from_icon_name(icon) : gtk_button_new_with_label(text);
    gtk_button_set_has_frame(GTK_BUTTON(b), FALSE);
    if (tip)
        gtk_widget_set_tooltip_text(b, tip);
    return b;
}

void set_dropdown(GtkWidget *dd, const std::vector<std::string> &items, const std::string &current)
{
    GListModel *m = g::string_list(items);
    gtk_drop_down_set_model(GTK_DROP_DOWN(dd), m);
    g_object_unref(m);
    auto it = std::find(items.begin(), items.end(), current);
    if (it != items.end())
        gtk_drop_down_set_selected(GTK_DROP_DOWN(dd), guint(it - items.begin()));
}

}  // namespace

// ==== Mc2vrViewport =============================================================================

namespace {

struct ViewportImpl {
    Document *doc = nullptr;
    GtkWidget *gl = nullptr, *status = nullptr;
    Renderer renderer;
    OrbitCamera camera;
    std::shared_ptr<const View> view;   // the document's view shown (status, framing)
    std::shared_ptr<const View> uploaded;   // what the renderer has (null: nothing yet)
    int width = 0, height = 0;          // the GL area's framebuffer (device pixels, from "resize")
    std::string framed_label;
    std::string status_text;
    bool gl_ok = false;
    float drag_x = 0, drag_y = 0;
};

guint viewport_message_signal, viewport_frame_signal;

}  // namespace

struct _Mc2vrViewport {
    GtkWidget parent_instance;
    ViewportImpl *d;
};

G_DEFINE_FINAL_TYPE(Mc2vrViewport, mc2vr_viewport, GTK_TYPE_WIDGET)

namespace {

void viewport_status(Mc2vrViewport *self);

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
}

void on_realize(GtkGLArea *area, Mc2vrViewport *self)
{
    gtk_gl_area_make_current(area);
    if (GError *err = gtk_gl_area_get_error(area)) {
        g::emit_message(self, viewport_message_signal, std::string("OpenGL: ") + err->message);
        return;
    }
    try {
        self->d->renderer.init();
        self->d->gl_ok = true;
    } catch (const std::exception &e) {
        g::emit_message(self, viewport_message_signal, std::string("OpenGL: ") + e.what());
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
    d.renderer.draw(width, height, d.camera, d.view->node_of(d.doc->selected_record()));
    g_signal_emit(self, viewport_frame_signal, 0, width, height);
    return TRUE;
}

void on_drag_begin(GtkGestureDrag *, double, double, Mc2vrViewport *self)
{
    self->d->drag_x = self->d->drag_y = 0;
}

void on_drag_update(GtkGestureDrag *gd, double dx, double dy, Mc2vrViewport *self)
{
    ViewportImpl &d = *self->d;
    float ddx = float(dx) - d.drag_x, ddy = float(dy) - d.drag_y;
    d.drag_x = float(dx);
    d.drag_y = float(dy);
    guint button = gtk_gesture_single_get_current_button(GTK_GESTURE_SINGLE(gd));
    GdkModifierType mods = gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(gd));
    if (button == GDK_BUTTON_PRIMARY && !(mods & GDK_SHIFT_MASK))
        d.camera.orbit(ddx, ddy);
    else
        d.camera.pan(ddx, ddy, gtk_widget_get_height(d.gl));
    gtk_gl_area_queue_render(GTK_GL_AREA(d.gl));
}

gboolean on_scroll(GtkEventControllerScroll *, double, double dy, Mc2vrViewport *self)
{
    self->d->camera.zoom(float(-dy));
    gtk_gl_area_queue_render(GTK_GL_AREA(self->d->gl));
    return TRUE;
}

}  // namespace

static void mc2vr_viewport_init(Mc2vrViewport *self)
{
    self->d = new ViewportImpl;
    ViewportImpl &d = *self->d;
    d.gl = gtk_gl_area_new();
    gtk_gl_area_set_required_version(GTK_GL_AREA(d.gl), 3, 3);
#if GTK_CHECK_VERSION(4, 12, 0)
    gtk_gl_area_set_allowed_apis(GTK_GL_AREA(d.gl), GDK_GL_API_GL);   // desktop GL: the shaders are 330 core
#endif
    gtk_gl_area_set_has_depth_buffer(GTK_GL_AREA(d.gl), TRUE);
    gtk_widget_set_hexpand(d.gl, TRUE);
    gtk_widget_set_vexpand(d.gl, TRUE);
    gtk_widget_set_size_request(d.gl, 400, 300);
    g_signal_connect(d.gl, "realize", G_CALLBACK(on_realize), self);
    g_signal_connect(d.gl, "unrealize", G_CALLBACK(on_unrealize), self);
    g_signal_connect(d.gl, "render", G_CALLBACK(on_render), self);
    g_signal_connect(d.gl, "resize", G_CALLBACK(on_resize), self);
    for (guint b : {GDK_BUTTON_PRIMARY, GDK_BUTTON_MIDDLE, GDK_BUTTON_SECONDARY}) {
        GtkGesture *drag = gtk_gesture_drag_new();
        gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(drag), b);
        g_signal_connect(drag, "drag-begin", G_CALLBACK(on_drag_begin), self);
        g_signal_connect(drag, "drag-update", G_CALLBACK(on_drag_update), self);
        gtk_widget_add_controller(d.gl, GTK_EVENT_CONTROLLER(drag));
    }
    GtkEventController *scroll = gtk_event_controller_scroll_new(GTK_EVENT_CONTROLLER_SCROLL_VERTICAL);
    g_signal_connect(scroll, "scroll", G_CALLBACK(on_scroll), self);
    gtk_widget_add_controller(d.gl, scroll);
    d.status = g::label("");
    gtk_label_set_ellipsize(GTK_LABEL(d.status), PANGO_ELLIPSIZE_END);
    gtk_widget_set_margin_start(d.status, 6);
    gtk_widget_set_margin_bottom(d.status, 4);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_box_append(GTK_BOX(box), d.gl);
    GtkWidget *hint = g::label("drag: orbit · shift / middle / right drag: pan · wheel: zoom", "dim");
    gtk_widget_set_margin_start(hint, 6);
    gtk_box_append(GTK_BOX(box), hint);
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

static void mc2vr_viewport_class_init(Mc2vrViewportClass *klass)
{
    GTK_WIDGET_CLASS(klass)->map = mc2vr_viewport_map;
    G_OBJECT_CLASS(klass)->dispose = mc2vr_viewport_dispose;
    G_OBJECT_CLASS(klass)->finalize = mc2vr_viewport_finalize;
    gtk_widget_class_set_layout_manager_type(GTK_WIDGET_CLASS(klass), GTK_TYPE_BIN_LAYOUT);
    gtk_widget_class_set_css_name(GTK_WIDGET_CLASS(klass), "mc2vr-viewport");
    viewport_message_signal = g::add_message_signal(MC2VR_TYPE_VIEWPORT);
    viewport_frame_signal = g_signal_new("frame-rendered", MC2VR_TYPE_VIEWPORT, G_SIGNAL_RUN_LAST, 0, nullptr, nullptr,
                                         nullptr, G_TYPE_NONE, 2, G_TYPE_INT, G_TYPE_INT);
}

GtkWidget *mc2vr_viewport_new(Document *doc)
{
    auto *self = MC2VR_VIEWPORT(g_object_new(MC2VR_TYPE_VIEWPORT, nullptr));
    self->d->doc = doc;
    return GTK_WIDGET(self);
}

void mc2vr_viewport_refresh(Mc2vrViewport *self)
{
    if (gtk_widget_get_mapped(GTK_WIDGET(self)))
        sync_view(self);
    gtk_gl_area_queue_render(GTK_GL_AREA(self->d->gl));
}

void mc2vr_viewport_frame(Mc2vrViewport *self)
{
    ViewportImpl &d = *self->d;
    if (d.view && d.view->error.empty())
        d.camera.frame(d.view->mesh->bbox);
    gtk_gl_area_queue_render(GTK_GL_AREA(d.gl));
}

const char *mc2vr_viewport_get_status(Mc2vrViewport *self)
{
    return self->d->status_text.c_str();
}

// ==== Mc2vrPropertiesPanel ======================================================================

namespace {

struct PropertiesImpl {
    Document *doc = nullptr;
    GtkWidget *list = nullptr, *search = nullptr;
    std::map<std::string, bool> expanded;   // per table path (default: expanded iff it holds an edit)
    guint timer = 0;
};

guint properties_message_signal;

struct RowData {
    Mc2vrPropertiesPanel *panel;
    KeyPath path;
};

}  // namespace

struct _Mc2vrPropertiesPanel {
    GtkWidget parent_instance;
    PropertiesImpl *d;
};

G_DEFINE_FINAL_TYPE(Mc2vrPropertiesPanel, mc2vr_properties_panel, GTK_TYPE_WIDGET)

namespace {

RowData *row_data(GtkWidget *owner, Mc2vrPropertiesPanel *panel, const KeyPath &path)
{
    auto *rd = new RowData{panel, path};
    g_object_set_data_full(G_OBJECT(owner), "row-data", rd, +[](gpointer p) { delete static_cast<RowData *>(p); });
    return rd;
}

void rebuild_properties(Mc2vrPropertiesPanel *self);

void on_value_activate(GtkEntry *e, RowData *rd)
{
    try {
        rd->panel->d->doc->set_property(rd->path, gtk_editable_get_text(GTK_EDITABLE(e)));
    } catch (const std::exception &ex) {
        g::emit_message(rd->panel, properties_message_signal, std::string("not set: ") + ex.what());
    }
}

void on_reset_clicked(GtkButton *, RowData *rd)
{
    rd->panel->d->doc->reset_property(rd->path);
}

void on_toggle_clicked(GtkButton *, RowData *rd)
{
    bool &open = rd->panel->d->expanded[join_path(rd->path)];
    open = !open;
    // rebuilding destroys this button (and rd): do it after the handler returns
    mc2vr_properties_panel_refresh(rd->panel, FALSE);
}

GtkWidget *value_label(const std::string &text)
{
    GtkWidget *v = g::label(text, "prop-value");
    gtk_label_set_selectable(GTK_LABEL(v), TRUE);
    gtk_label_set_ellipsize(GTK_LABEL(v), PANGO_ELLIPSIZE_END);
    gtk_widget_set_hexpand(v, TRUE);
    return v;
}

void rebuild_properties(Mc2vrPropertiesPanel *self)
{
    PropertiesImpl &d = *self->d;
    while (GtkWidget *c = gtk_widget_get_first_child(d.list))
        gtk_list_box_remove(GTK_LIST_BOX(d.list), c);
    std::vector<PropertyRow> rows = d.doc->properties();
    if (!d.doc->error().empty()) {
        GtkWidget *l = g::label("Doesn't resolve: " + d.doc->error());
        gtk_label_set_wrap(GTK_LABEL(l), TRUE);
        gtk_list_box_append(GTK_LIST_BOX(d.list), l);
    }
    std::string filter = lower(gtk_editable_get_text(GTK_EDITABLE(d.search)));
    // filtering: a row shows if its path or value matches, and so do its ancestors
    std::vector<bool> show(rows.size(), filter.empty());
    if (!filter.empty())
        for (std::size_t i = 0; i < rows.size(); i++)
            if (lower(join_path(rows[i].path)).find(filter) != std::string::npos ||
                lower(rows[i].value).find(filter) != std::string::npos) {
                show[i] = true;
                for (std::size_t j = 0; j < i; j++)
                    if (rows[j].path.size() < rows[i].path.size() &&
                        std::equal(rows[j].path.begin(), rows[j].path.end(), rows[i].path.begin()))
                        show[j] = true;
            }
    int hidden_below = -1;   // depth of a collapsed table whose rows are skipped
    int shown = 0;
    for (std::size_t i = 0; i < rows.size(); i++) {
        const PropertyRow &r = rows[i];
        if (hidden_below >= 0 && r.depth > hidden_below)
            continue;
        hidden_below = -1;
        if (!show[i])
            continue;
        bool open = true;
        if (r.table) {
            auto it = d.expanded.try_emplace(join_path(r.path), r.overridden).first;
            open = it->second || !filter.empty();
            if (!open)
                hidden_below = r.depth;
        }
        if (++shown > 5000)
            break;
        GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        gtk_widget_set_margin_start(box, 4 + 16 * r.depth);
        if (r.table) {
            GtkWidget *t = flat_button(nullptr, open ? "▾" : "▸", nullptr);
            g_signal_connect(t, "clicked", G_CALLBACK(on_toggle_clicked), row_data(t, self, r.path));
            gtk_box_append(GTK_BOX(box), t);
        }
        GtkWidget *name = g::label(r.name + (r.rows ? " [rows]" : ""), "prop-name");
        gtk_widget_add_css_class(name, origin_class(r.origin));
        gtk_box_append(GTK_BOX(box), name);
        if (r.table) {
            gtk_widget_set_hexpand(name, TRUE);
        } else if (r.editable) {
            GtkWidget *e = gtk_entry_new();
            gtk_editable_set_text(GTK_EDITABLE(e), r.value.c_str());
            gtk_editable_set_width_chars(GTK_EDITABLE(e), 18);
            gtk_widget_set_hexpand(e, TRUE);
            gtk_widget_add_css_class(e, "prop-value");
            gtk_widget_set_tooltip_text(e, "Enter: set in this file (a TOML value)");
            g_signal_connect(e, "activate", G_CALLBACK(on_value_activate), row_data(e, self, r.path));
            gtk_box_append(GTK_BOX(box), e);
        } else {
            gtk_box_append(GTK_BOX(box), value_label(r.value));
        }
        if (!r.table && r.editable && r.origin == Origin::ThisLayer && r.path.size() > 1) {
            GtkWidget *reset = flat_button("edit-undo-symbolic", nullptr, "Remove from this file (inherit it again)");
            g_signal_connect(reset, "clicked", G_CALLBACK(on_reset_clicked), row_data(reset, self, r.path));
            gtk_box_append(GTK_BOX(box), reset);
        }
        GtkWidget *src = g::label(r.origin == Origin::ThisLayer ? origin_name(r.origin) : r.source, "dim");
        gtk_widget_add_css_class(src, origin_class(r.origin));
        gtk_widget_set_tooltip_text(src, (std::string(origin_name(r.origin)) + ": " + r.source).c_str());
        gtk_box_append(GTK_BOX(box), src);
        gtk_list_box_append(GTK_LIST_BOX(d.list), box);
    }
}

}  // namespace

static void mc2vr_properties_panel_init(Mc2vrPropertiesPanel *self)
{
    self->d = new PropertiesImpl;
    PropertiesImpl &d = *self->d;
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_box_append(GTK_BOX(box), g::label("Properties (resolved)", "heading"));
    GtkWidget *legend = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    for (Origin o : {Origin::ThisLayer, Origin::Fragment, Origin::Parent, Origin::Stock})
        gtk_box_append(GTK_BOX(legend), g::label(origin_name(o), origin_class(o)));
    gtk_box_append(GTK_BOX(box), legend);
    d.search = gtk_search_entry_new();
    g_signal_connect(d.search, "search-changed", G_CALLBACK(+[](GtkSearchEntry *, gpointer self) {
        rebuild_properties(MC2VR_PROPERTIES_PANEL(self));
    }), self);
    gtk_box_append(GTK_BOX(box), d.search);
    d.list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(d.list), GTK_SELECTION_NONE);
    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), d.list);
    gtk_widget_set_vexpand(scroll, TRUE);
    gtk_box_append(GTK_BOX(box), scroll);
    g::set_child(GTK_WIDGET(self), box);
}

static void mc2vr_properties_panel_dispose(GObject *obj)
{
    auto *self = MC2VR_PROPERTIES_PANEL(obj);
    if (self->d->timer) {
        g_source_remove(self->d->timer);
        self->d->timer = 0;
    }
    g::clear_children(GTK_WIDGET(obj));
    G_OBJECT_CLASS(mc2vr_properties_panel_parent_class)->dispose(obj);
}

static void mc2vr_properties_panel_finalize(GObject *obj)
{
    delete MC2VR_PROPERTIES_PANEL(obj)->d;
    G_OBJECT_CLASS(mc2vr_properties_panel_parent_class)->finalize(obj);
}

static void mc2vr_properties_panel_class_init(Mc2vrPropertiesPanelClass *klass)
{
    G_OBJECT_CLASS(klass)->dispose = mc2vr_properties_panel_dispose;
    G_OBJECT_CLASS(klass)->finalize = mc2vr_properties_panel_finalize;
    gtk_widget_class_set_layout_manager_type(GTK_WIDGET_CLASS(klass), GTK_TYPE_BIN_LAYOUT);
    gtk_widget_class_set_css_name(GTK_WIDGET_CLASS(klass), "mc2vr-properties");
    properties_message_signal = g::add_message_signal(MC2VR_TYPE_PROPERTIES_PANEL);
}

GtkWidget *mc2vr_properties_panel_new(Document *doc)
{
    auto *self = MC2VR_PROPERTIES_PANEL(g_object_new(MC2VR_TYPE_PROPERTIES_PANEL, nullptr));
    self->d->doc = doc;
    rebuild_properties(self);
    return GTK_WIDGET(self);
}

void mc2vr_properties_panel_refresh(Mc2vrPropertiesPanel *self, gboolean now)
{
    PropertiesImpl &d = *self->d;
    if (d.timer)
        g_source_remove(d.timer);
    d.timer = 0;
    if (now) {
        rebuild_properties(self);
        return;
    }
    d.timer = g_timeout_add(200, +[](gpointer p) -> gboolean {
        auto *self = MC2VR_PROPERTIES_PANEL(p);
        self->d->timer = 0;
        rebuild_properties(self);
        return G_SOURCE_REMOVE;
    }, self);
}

// ==== Mc2vrRecordList ===========================================================================

namespace {

struct RecordsImpl {
    Document *doc = nullptr;
    GtkWidget *list = nullptr, *parent = nullptr, *fields = nullptr;
    std::array<GtkWidget *, 6> spins{};
    std::vector<std::string> names;
    bool filled = false;
    bool updating = false;
};

guint records_message_signal;

}  // namespace

struct _Mc2vrRecordList {
    GtkWidget parent_instance;
    RecordsImpl *d;
};

G_DEFINE_FINAL_TYPE(Mc2vrRecordList, mc2vr_record_list, GTK_TYPE_WIDGET)

namespace {

void load_record_fields(Mc2vrRecordList *self)
{
    RecordsImpl &d = *self->d;
    auto r = d.doc->record(d.doc->selected_record());
    d.updating = true;
    gtk_widget_set_sensitive(d.fields, r.has_value());
    gtk_widget_set_visible(d.fields, !d.names.empty());
    if (r) {
        for (std::size_t k = 0; k < 3; k++) {
            gtk_spin_button_set_value(GTK_SPIN_BUTTON(d.spins[k]), r->offset[k]);
            gtk_spin_button_set_value(GTK_SPIN_BUTTON(d.spins[3 + k]), r->rotation[k]);
        }
        gtk_label_set_text(GTK_LABEL(d.parent), ("parent: " + r->parent).c_str());
    } else {
        gtk_label_set_text(GTK_LABEL(d.parent), "");
    }
    d.updating = false;
}

void on_spin(GtkSpinButton *, Mc2vrRecordList *self)
{
    RecordsImpl &d = *self->d;
    if (d.updating || d.doc->selected_record().empty())
        return;
    std::array<double, 3> off, rot;
    for (std::size_t k = 0; k < 3; k++) {
        off[k] = gtk_spin_button_get_value(GTK_SPIN_BUTTON(d.spins[k]));
        rot[k] = gtk_spin_button_get_value(GTK_SPIN_BUTTON(d.spins[3 + k]));
    }
    try {
        d.doc->set_record(d.doc->selected_record(), off, rot);
    } catch (const std::exception &e) {
        g::emit_message(self, records_message_signal, e.what());
    }
}

void on_record_row(GtkListBox *, GtkListBoxRow *row, Mc2vrRecordList *self)
{
    RecordsImpl &d = *self->d;
    if (d.updating || !row)
        return;
    int i = gtk_list_box_row_get_index(row);
    if (i >= 0 && std::size_t(i) < d.names.size()) {
        d.doc->select_record(d.names[std::size_t(i)]);
        load_record_fields(self);
    }
}

GtkWidget *labeled_spin(Mc2vrRecordList *self, std::size_t idx, const char *text, double lo, double hi, double step,
                        int digits)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    GtkWidget *l = gtk_label_new(text);
    gtk_widget_set_size_request(l, 14, -1);
    GtkWidget *s = gtk_spin_button_new_with_range(lo, hi, step);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(s), guint(digits));
    gtk_widget_set_hexpand(s, TRUE);
    g_signal_connect(s, "value-changed", G_CALLBACK(on_spin), self);
    self->d->spins[idx] = s;
    gtk_box_append(GTK_BOX(box), l);
    gtk_box_append(GTK_BOX(box), s);
    return box;
}

}  // namespace

static void mc2vr_record_list_init(Mc2vrRecordList *self)
{
    self->d = new RecordsImpl;
    RecordsImpl &d = *self->d;
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_box_append(GTK_BOX(box), g::label("Records", "heading"));
    d.list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(d.list), GTK_SELECTION_SINGLE);
    gtk_widget_add_css_class(d.list, "boxed-list");
    g_signal_connect(d.list, "row-selected", G_CALLBACK(on_record_row), self);
    gtk_box_append(GTK_BOX(box), d.list);
    d.fields = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    d.parent = g::label("", "dim");
    gtk_box_append(GTK_BOX(d.fields), d.parent);
    gtk_box_append(GTK_BOX(d.fields), g::label("offset (m, from the parent's rest origin, model axes)", "dim"));
    const char *axes[] = {"X", "Y", "Z"};
    for (std::size_t k = 0; k < 3; k++)
        gtk_box_append(GTK_BOX(d.fields), labeled_spin(self, k, axes[k], -5, 5, 0.005, 4));
    gtk_box_append(GTK_BOX(d.fields), g::label("rotation (XYZ Euler degrees, model axes)", "dim"));
    for (std::size_t k = 0; k < 3; k++)
        gtk_box_append(GTK_BOX(d.fields), labeled_spin(self, 3 + k, axes[k], -360, 360, 1, 2));
    gtk_box_append(GTK_BOX(box), d.fields);
    g::set_child(GTK_WIDGET(self), box);
}

static void mc2vr_record_list_dispose(GObject *obj)
{
    g::clear_children(GTK_WIDGET(obj));
    G_OBJECT_CLASS(mc2vr_record_list_parent_class)->dispose(obj);
}

static void mc2vr_record_list_finalize(GObject *obj)
{
    delete MC2VR_RECORD_LIST(obj)->d;
    G_OBJECT_CLASS(mc2vr_record_list_parent_class)->finalize(obj);
}

static void mc2vr_record_list_class_init(Mc2vrRecordListClass *klass)
{
    G_OBJECT_CLASS(klass)->dispose = mc2vr_record_list_dispose;
    G_OBJECT_CLASS(klass)->finalize = mc2vr_record_list_finalize;
    gtk_widget_class_set_layout_manager_type(GTK_WIDGET_CLASS(klass), GTK_TYPE_BIN_LAYOUT);
    gtk_widget_class_set_css_name(GTK_WIDGET_CLASS(klass), "mc2vr-records");
    records_message_signal = g::add_message_signal(MC2VR_TYPE_RECORD_LIST);
}

GtkWidget *mc2vr_record_list_new(Document *doc)
{
    auto *self = MC2VR_RECORD_LIST(g_object_new(MC2VR_TYPE_RECORD_LIST, nullptr));
    self->d->doc = doc;
    mc2vr_record_list_refresh(self);
    return GTK_WIDGET(self);
}

void mc2vr_record_list_refresh(Mc2vrRecordList *self)
{
    RecordsImpl &d = *self->d;
    std::vector<Record> recs = d.doc->records();
    std::vector<std::string> names;
    for (const Record &r : recs)
        names.push_back(r.name);
    d.updating = true;
    if (names != d.names || !d.filled) {
        d.names = names;
        d.filled = true;
        while (GtkWidget *c = gtk_widget_get_first_child(d.list))
            gtk_list_box_remove(GTK_LIST_BOX(d.list), c);
        for (const std::string &n : names) {
            GtkWidget *l = g::label(n, "prop-name");
            gtk_widget_set_margin_start(l, 6);
            gtk_widget_set_margin_top(l, 3);
            gtk_widget_set_margin_bottom(l, 3);
            gtk_list_box_append(GTK_LIST_BOX(d.list), l);
        }
        if (names.empty())
            gtk_list_box_append(GTK_LIST_BOX(d.list), g::label("(this file defines no records)", "dim"));
    }
    auto it = std::find(names.begin(), names.end(), d.doc->selected_record());
    if (it != names.end())
        gtk_list_box_select_row(GTK_LIST_BOX(d.list), gtk_list_box_get_row_at_index(GTK_LIST_BOX(d.list), int(it - names.begin())));
    d.updating = false;
    load_record_fields(self);
}

// ==== Mc2vrHostPicker ===========================================================================

namespace {

struct HostImpl {
    Document *doc = nullptr;
    GtkWidget *dd = nullptr, *used = nullptr;
    std::vector<std::string> hosts;
    bool updating = false;
};

guint host_message_signal;

}  // namespace

struct _Mc2vrHostPicker {
    GtkWidget parent_instance;
    HostImpl *d;
};

G_DEFINE_FINAL_TYPE(Mc2vrHostPicker, mc2vr_host_picker, GTK_TYPE_WIDGET)

static void mc2vr_host_picker_init(Mc2vrHostPicker *self)
{
    self->d = new HostImpl;
    HostImpl &d = *self->d;
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_box_append(GTK_BOX(box), g::label("Preview on", "heading"));
    d.dd = gtk_drop_down_new(nullptr, nullptr);
    gtk_widget_set_tooltip_text(d.dd, "A fragment is previewed (and resolved) on one of the assets including it");
    g_signal_connect(d.dd, "notify::selected", G_CALLBACK(+[](GObject *dd, GParamSpec *, gpointer p) {
        auto *self = MC2VR_HOST_PICKER(p);
        HostImpl &d = *self->d;
        if (d.updating)
            return;
        guint i = gtk_drop_down_get_selected(GTK_DROP_DOWN(dd));
        if (i >= d.hosts.size())
            return;
        try {
            d.doc->set_preview_host(d.hosts[i]);
        } catch (const std::exception &e) {
            g::emit_message(self, host_message_signal, e.what());
        }
    }), self);
    gtk_box_append(GTK_BOX(box), d.dd);
    d.used = g::label("", "dim");
    GtkWidget *exp = gtk_expander_new("Included by");
    gtk_expander_set_child(GTK_EXPANDER(exp), d.used);
    gtk_box_append(GTK_BOX(box), exp);
    g::set_child(GTK_WIDGET(self), box);
}

static void mc2vr_host_picker_dispose(GObject *obj)
{
    g::clear_children(GTK_WIDGET(obj));
    G_OBJECT_CLASS(mc2vr_host_picker_parent_class)->dispose(obj);
}

static void mc2vr_host_picker_finalize(GObject *obj)
{
    delete MC2VR_HOST_PICKER(obj)->d;
    G_OBJECT_CLASS(mc2vr_host_picker_parent_class)->finalize(obj);
}

static void mc2vr_host_picker_class_init(Mc2vrHostPickerClass *klass)
{
    G_OBJECT_CLASS(klass)->dispose = mc2vr_host_picker_dispose;
    G_OBJECT_CLASS(klass)->finalize = mc2vr_host_picker_finalize;
    gtk_widget_class_set_layout_manager_type(GTK_WIDGET_CLASS(klass), GTK_TYPE_BIN_LAYOUT);
    gtk_widget_class_set_css_name(GTK_WIDGET_CLASS(klass), "mc2vr-host-picker");
    host_message_signal = g::add_message_signal(MC2VR_TYPE_HOST_PICKER);
}

GtkWidget *mc2vr_host_picker_new(Document *doc)
{
    auto *self = MC2VR_HOST_PICKER(g_object_new(MC2VR_TYPE_HOST_PICKER, nullptr));
    self->d->doc = doc;
    mc2vr_host_picker_refresh(self);
    return GTK_WIDGET(self);
}

void mc2vr_host_picker_refresh(Mc2vrHostPicker *self)
{
    HostImpl &d = *self->d;
    std::vector<std::string> hosts = d.doc->included_by();
    d.updating = true;
    if (hosts != d.hosts) {
        d.hosts = hosts;
        set_dropdown(d.dd, hosts, d.doc->preview_host());
        std::string used = std::to_string(hosts.size()) + " assets:";
        for (const std::string &h : hosts)
            used += "\n  " + h;
        gtk_label_set_text(GTK_LABEL(d.used), hosts.empty() ? "no asset includes this fragment" : used.c_str());
    } else {
        auto it = std::find(hosts.begin(), hosts.end(), d.doc->preview_host());
        if (it != hosts.end())
            gtk_drop_down_set_selected(GTK_DROP_DOWN(d.dd), guint(it - hosts.begin()));
    }
    gtk_widget_set_sensitive(d.dd, !hosts.empty());
    d.updating = false;
}
