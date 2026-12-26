#include "editor/app/host_picker.hpp"

#include <algorithm>
#include <string>
#include <vector>

#include "editor/app/component.hpp"
#include "editor/app/gobject_util.hpp"

using namespace mc2vr::editor;
namespace g = mc2vr::editor::gobj;

namespace {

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

namespace {

struct HostImpl {
    Document *doc = nullptr;
    GtkWidget *dd = nullptr, *used = nullptr;
    std::vector<std::string> hosts;
    bool updating = false;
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
            mc2vr_component_message(MC2VR_COMPONENT(self), e.what());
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

static void host_picker_component_init(Mc2vrComponentInterface *iface)
{
    iface->refresh = host_picker_refresh;
}
