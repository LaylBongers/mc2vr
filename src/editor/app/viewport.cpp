#include "editor/app/viewport.hpp"

#include <epoxy/gl.h>

#include <memory>
#include <string>

#include "editor/app/component.hpp"
#include "editor/app/gobject_util.hpp"
#include "editor/model/camera.hpp"
#include "editor/render/renderer.hpp"

using namespace mc2vr::editor;
namespace g = mc2vr::editor::gobj;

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
    d.renderer.draw(width, height, d.camera, d.view->node_of(d.doc->selected_record()));
    g_signal_emit(self, frame_signal, 0, width, height);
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
    frame_signal = g_signal_new("frame-rendered", MC2VR_TYPE_VIEWPORT, G_SIGNAL_RUN_LAST, 0, nullptr, nullptr,
                                         nullptr, G_TYPE_NONE, 2, G_TYPE_INT, G_TYPE_INT);
}

GtkWidget *mc2vr_viewport_new(Document *doc)
{
    auto *self = MC2VR_VIEWPORT(g_object_new(MC2VR_TYPE_VIEWPORT, nullptr));
    self->d->doc = doc;
    return GTK_WIDGET(self);
}

// any change: a new view (content, preview) is taken, a selection redraws
static void viewport_refresh(Mc2vrComponent *component, Mc2vrChange)
{
    auto *self = MC2VR_VIEWPORT(component);
    if (gtk_widget_get_mapped(GTK_WIDGET(self)))
        sync_view(self);
    gtk_gl_area_queue_render(GTK_GL_AREA(self->d->gl));
}

static void viewport_component_init(Mc2vrComponentInterface *iface)
{
    iface->refresh = viewport_refresh;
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
