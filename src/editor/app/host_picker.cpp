#include "editor/app/host_picker.hpp"

#include <algorithm>
#include <string>
#include <vector>

#include "editor/app/component.hpp"
#include "editor/app/gobject_util.hpp"
#include "editor/app/list_picker.hpp"
#include "editor/app/pick_button.hpp"

using namespace mc2vr::editor;
namespace g = mc2vr::editor::gobj;

namespace {

struct HostImpl {
    Document *doc = nullptr;
    GtkWidget *button = nullptr, *dialog = nullptr;   // dialog: an open list picker (weak)
    std::vector<std::string> hosts;
};

}  // namespace

struct _Mc2vrHostPicker {
    GtkWidget parent_instance;
    HostImpl *d;
};

static void host_picker_component_init(Mc2vrComponentInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(Mc2vrHostPicker, mc2vr_host_picker, GTK_TYPE_WIDGET,
                              G_IMPLEMENT_INTERFACE(MC2VR_TYPE_COMPONENT, host_picker_component_init))

static void host_picker_refresh(Mc2vrComponent *component, Mc2vrChange change);

static void mc2vr_host_picker_init(Mc2vrHostPicker *self)
{
    self->d = new HostImpl;
    HostImpl &d = *self->d;
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *label = g::label("Preview on", "dim-label");
    gtk_widget_set_valign(label, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(box), label);
    d.button = mc2vr_pick_button_new();
    gtk_widget_set_size_request(d.button, 260, -1);
    gtk_accessible_update_property(GTK_ACCESSIBLE(d.button), GTK_ACCESSIBLE_PROPERTY_LABEL, "Preview on", -1);
    g_signal_connect_swapped(d.button, "choose", G_CALLBACK(+[](Mc2vrHostPicker *self) {
        HostImpl &d = *self->d;
        if (d.dialog)
            gtk_window_destroy(GTK_WINDOW(d.dialog));
        d.dialog = mc2vr_list_picker_new(d.hosts, "Preview on");
        g_object_add_weak_pointer(G_OBJECT(d.dialog), reinterpret_cast<gpointer *>(&d.dialog));
        g_signal_connect_object(d.dialog, "picked", G_CALLBACK(+[](GtkWidget *, const char *host, gpointer p) {
            auto *self = MC2VR_HOST_PICKER(p);
            try {
                self->d->doc->set_preview_host(host);
            } catch (const std::exception &e) {
                mc2vr_component_message(MC2VR_COMPONENT(self), e.what());
            }
        }), self, G_CONNECT_DEFAULT);
        if (GtkRoot *root = gtk_widget_get_root(GTK_WIDGET(self)))
            if (GTK_IS_WINDOW(root))
                gtk_window_set_transient_for(GTK_WINDOW(d.dialog), GTK_WINDOW(root));
        gtk_window_present(GTK_WINDOW(d.dialog));
    }), self);
    gtk_box_append(GTK_BOX(box), d.button);
    g::set_child(GTK_WIDGET(self), box);
}

static void mc2vr_host_picker_dispose(GObject *obj)
{
    if (GtkWidget *dialog = MC2VR_HOST_PICKER(obj)->d->dialog)
        gtk_window_destroy(GTK_WINDOW(dialog));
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
}

GtkWidget *mc2vr_host_picker_new(Document *doc)
{
    auto *self = MC2VR_HOST_PICKER(g_object_new(MC2VR_TYPE_HOST_PICKER, nullptr));
    self->d->doc = doc;
    host_picker_refresh(MC2VR_COMPONENT(self), MC2VR_CHANGE_CONTENT);
    return GTK_WIDGET(self);
}

// the includers and the host follow content changes (another file's `include`)
static void host_picker_refresh(Mc2vrComponent *component, Mc2vrChange change)
{
    if (!(change & MC2VR_CHANGE_CONTENT))
        return;
    auto *self = MC2VR_HOST_PICKER(component);
    HostImpl &d = *self->d;
    d.hosts = d.doc->included_by();
    // the includers in the tooltip (the list picker offers them)
    std::string tip = d.hosts.empty() ? "Included by no asset: nothing to preview it on" : "Included by:";
    for (const std::string &h : d.hosts)
        tip += "\n  " + h;
    const std::string &host = d.doc->preview_host();
    mc2vr_pick_button_set_value(MC2VR_PICK_BUTTON(d.button), host.c_str(), "", host.empty());
    mc2vr_pick_button_set_choosable(MC2VR_PICK_BUTTON(d.button), !d.hosts.empty(), tip.c_str());
}

static void host_picker_component_init(Mc2vrComponentInterface *iface)
{
    iface->refresh = host_picker_refresh;
}
