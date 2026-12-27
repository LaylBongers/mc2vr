#include "editor/app/field_inspector.hpp"

#include <string>

#include "editor/app/component.hpp"
#include "editor/app/field_list.hpp"
#include "editor/app/badge.hpp"
#include "editor/app/gobject_util.hpp"

using namespace mc2vr::editor;
namespace g = mc2vr::editor::gobj;

namespace {

struct InspectorImpl {
    Document *doc = nullptr;
    InspectSource source;
    std::string key, none;
    GtkWidget *title = nullptr, *subtitle = nullptr, *badge = nullptr, *fields = nullptr, *scroll = nullptr;
};

enum { PROP_0, PROP_KEY, N_PROPS };
GParamSpec *props[N_PROPS];

}  // namespace

struct _Mc2vrFieldInspector {
    GtkWidget parent_instance;
    InspectorImpl *d;
};

static void field_inspector_component_init(Mc2vrComponentInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(Mc2vrFieldInspector, mc2vr_field_inspector, GTK_TYPE_WIDGET,
                              G_IMPLEMENT_INTERFACE(MC2VR_TYPE_COMPONENT, field_inspector_component_init))

namespace {

void sync_inspector(Mc2vrFieldInspector *self)
{
    InspectorImpl &d = *self->d;
    if (!d.doc || !d.source)
        return;
    Inspected in = d.key.empty() ? Inspected{} : d.source(*d.doc, d.key);
    gtk_label_set_text(GTK_LABEL(d.title), in.found ? in.title.c_str() : d.none.c_str());
    gtk_label_set_text(GTK_LABEL(d.subtitle), in.subtitle.c_str());
    gtk_widget_set_visible(d.subtitle, in.found && !in.subtitle.empty());
    gtk_widget_set_visible(d.badge, in.found);
    if (in.found)
        mc2vr_badge_set(d.badge, in.origin, in.source);
    mc2vr_field_list_set_fields(MC2VR_FIELD_LIST(d.fields), in.fields);
}

}  // namespace

static void mc2vr_field_inspector_init(Mc2vrFieldInspector *self)
{
    self->d = new InspectorImpl;
    InspectorImpl &d = *self->d;
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    g::set_margins(box, 8, 6, 6);   // the panel padding (the column has none)
    GtkWidget *head = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    d.title = g::label("", "heading");
    gtk_label_set_wrap(GTK_LABEL(d.title), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(d.title), PANGO_WRAP_WORD_CHAR);
    gtk_widget_set_hexpand(d.title, TRUE);
    gtk_box_append(GTK_BOX(head), d.title);
    d.badge = mc2vr_badge_new();
    gtk_box_append(GTK_BOX(head), d.badge);
    gtk_box_append(GTK_BOX(box), head);
    d.subtitle = g::label("", "dim-label");
    gtk_label_set_wrap(GTK_LABEL(d.subtitle), TRUE);
    gtk_box_append(GTK_BOX(box), d.subtitle);
    GtkWidget *scroll = d.scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand(scroll, TRUE);
    gtk_box_append(GTK_BOX(box), scroll);
    g::set_child(GTK_WIDGET(self), box);
}

static void mc2vr_field_inspector_dispose(GObject *obj)
{
    g::clear_children(GTK_WIDGET(obj));
    G_OBJECT_CLASS(mc2vr_field_inspector_parent_class)->dispose(obj);
}

static void mc2vr_field_inspector_finalize(GObject *obj)
{
    delete MC2VR_FIELD_INSPECTOR(obj)->d;
    G_OBJECT_CLASS(mc2vr_field_inspector_parent_class)->finalize(obj);
}

static void mc2vr_field_inspector_set_property(GObject *obj, guint id, const GValue *value, GParamSpec *spec)
{
    auto *self = MC2VR_FIELD_INSPECTOR(obj);
    if (id != PROP_KEY) {
        G_OBJECT_WARN_INVALID_PROPERTY_ID(obj, id, spec);
        return;
    }
    const char *k = g_value_get_string(value);
    std::string key = k ? k : "";
    if (key == self->d->key)
        return;
    self->d->key = key;
    g_object_notify_by_pspec(obj, props[PROP_KEY]);
    sync_inspector(self);
}

static void mc2vr_field_inspector_get_property(GObject *obj, guint id, GValue *value, GParamSpec *spec)
{
    if (id == PROP_KEY)
        g_value_set_string(value, MC2VR_FIELD_INSPECTOR(obj)->d->key.c_str());
    else
        G_OBJECT_WARN_INVALID_PROPERTY_ID(obj, id, spec);
}

static void mc2vr_field_inspector_class_init(Mc2vrFieldInspectorClass *klass)
{
    GObjectClass *oc = G_OBJECT_CLASS(klass);
    oc->dispose = mc2vr_field_inspector_dispose;
    oc->finalize = mc2vr_field_inspector_finalize;
    oc->set_property = mc2vr_field_inspector_set_property;
    oc->get_property = mc2vr_field_inspector_get_property;
    props[PROP_KEY] = g_param_spec_string("key", nullptr, "The inspected item (\"\" = none)", "",
                                          GParamFlags(G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY));
    g_object_class_install_properties(oc, N_PROPS, props);
    gtk_widget_class_set_layout_manager_type(GTK_WIDGET_CLASS(klass), GTK_TYPE_BIN_LAYOUT);
    gtk_widget_class_set_css_name(GTK_WIDGET_CLASS(klass), "mc2vr-field-inspector");
}

static void field_inspector_refresh(Mc2vrComponent *component, Mc2vrChange change)
{
    if (change & MC2VR_CHANGE_CONTENT)
        sync_inspector(MC2VR_FIELD_INSPECTOR(component));
}

static void field_inspector_component_init(Mc2vrComponentInterface *iface)
{
    iface->refresh = field_inspector_refresh;
    iface->commit = [](Mc2vrComponent *c) { mc2vr_field_list_commit(MC2VR_FIELD_LIST(MC2VR_FIELD_INSPECTOR(c)->d->fields)); };
}

GtkWidget *mc2vr_field_inspector_new(Document *doc, InspectSource source, const char *none)
{
    auto *self = MC2VR_FIELD_INSPECTOR(g_object_new(MC2VR_TYPE_FIELD_INSPECTOR, nullptr));
    InspectorImpl &d = *self->d;
    d.doc = doc;
    d.source = std::move(source);
    d.none = none ? none : "";
    d.fields = mc2vr_field_list_new(doc);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(d.scroll), d.fields);
    g::relay_messages(d.fields, GTK_WIDGET(self));
    g_signal_connect_object(d.fields, "open-asset", G_CALLBACK(+[](GtkWidget *, const char *id, gpointer self) {
        mc2vr_component_open_asset(MC2VR_COMPONENT(self), id);
    }), self, G_CONNECT_DEFAULT);
    sync_inspector(self);
    return GTK_WIDGET(self);
}
