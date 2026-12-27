#include "editor/app/node_inspector.hpp"

#include <array>
#include <cctype>
#include <optional>
#include <string>
#include <vector>

#include "editor/app/component.hpp"
#include "editor/app/field_list.hpp"
#include "editor/app/badge.hpp"
#include "editor/app/gobject_util.hpp"

using namespace mc2vr::editor;
namespace g = mc2vr::editor::gobj;

namespace {

struct NodeInspectorImpl {
    Document *doc = nullptr;
    ModelNodes nodes;   // as of the last content refresh
    GtkWidget *title = nullptr, *badge = nullptr, *kind = nullptr, *fields = nullptr, *scroll = nullptr;
};

}  // namespace

struct _Mc2vrNodeInspector {
    GtkWidget parent_instance;
    NodeInspectorImpl *d;
};

static void node_inspector_component_init(Mc2vrComponentInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(Mc2vrNodeInspector, mc2vr_node_inspector, GTK_TYPE_WIDGET,
                              G_IMPLEMENT_INTERFACE(MC2VR_TYPE_COMPONENT, node_inspector_component_init))

namespace {

Value vec3_value(const std::array<double, 3> &v)
{
    return Value::array({Value::real(v[0]), Value::real(v[1]), Value::real(v[2])});
}

// The selected node's header and fields; a hardpoint under a transform preview (a gizmo drag)
// shows the previewed offset / rotation.
void show_node(Mc2vrNodeInspector *self)
{
    NodeInspectorImpl &d = *self->d;
    int i = d.nodes.find(d.doc->selected_node());
    if (i < 0) {
        gtk_label_set_text(GTK_LABEL(d.title), d.nodes.nodes.empty() ? "No nodes" : "Select a node");
        gtk_widget_set_visible(d.badge, FALSE);
        gtk_widget_set_visible(d.kind, FALSE);
        mc2vr_field_list_set_fields(MC2VR_FIELD_LIST(d.fields), {});
        return;
    }
    const ModelNode &n = d.nodes.nodes[std::size_t(i)];
    gtk_label_set_text(GTK_LABEL(d.title), n.label.c_str());
    gtk_widget_set_visible(d.badge, TRUE);
    mc2vr_badge_set(d.badge, n.origin, n.source);
    std::string kind = node_kind_name(n.kind);
    kind[0] = char(std::toupper(static_cast<unsigned char>(kind[0])));
    if (n.parent >= 0)
        kind += " · parent " + d.nodes.nodes[std::size_t(n.parent)].label;
    if (!n.children.empty())
        kind += " · " + std::to_string(n.children.size()) + (n.children.size() == 1 ? " child" : " children");
    gtk_label_set_text(GTK_LABEL(d.kind), kind.c_str());
    gtk_widget_set_visible(d.kind, TRUE);
    std::vector<Field> fields = n.fields;
    const std::optional<Hardpoint> &p = d.doc->previewed();
    if (n.editable && p && p->name == n.name)
        for (Field &f : fields) {
            if (f.path.size() == 3 && f.path[2] == "offset")
                f.data = vec3_value(p->offset);
            else if (f.path.size() == 3 && f.path[2] == "rotation")
                f.data = vec3_value(p->rotation);
        }
    mc2vr_field_list_set_fields(MC2VR_FIELD_LIST(d.fields), fields);
}

// A hardpoint's offset / rotation change in progress: the view previews it.
void on_previewing(GtkWidget *, gpointer path_p, gpointer values_p, Mc2vrNodeInspector *self)
{
    NodeInspectorImpl &d = *self->d;
    const KeyPath &path = *static_cast<const KeyPath *>(path_p);
    const auto &values = *static_cast<const std::vector<double> *>(values_p);
    if (path.size() != 3 || values.size() != 3 || (path[2] != "offset" && path[2] != "rotation"))
        return;
    std::optional<Hardpoint> h = d.doc->hardpoint(path[1]);
    if (!h)
        return;
    const std::optional<Hardpoint> &p = d.doc->previewed();
    if (p && p->name == h->name)   // the other vector's preview so far
        h = p;
    std::array<double, 3> &v = path[2] == "offset" ? h->offset : h->rotation;
    for (std::size_t k = 0; k < 3; k++)
        v[k] = values[k];
    d.doc->preview_hardpoint(h->name, h->offset, h->rotation);   // false (nothing drawn): the commit shows it
}

}  // namespace

static void mc2vr_node_inspector_init(Mc2vrNodeInspector *self)
{
    self->d = new NodeInspectorImpl;
    NodeInspectorImpl &d = *self->d;
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    GtkWidget *head = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    d.title = g::label("", "heading");
    gtk_label_set_wrap(GTK_LABEL(d.title), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(d.title), PANGO_WRAP_WORD_CHAR);
    gtk_widget_set_hexpand(d.title, TRUE);
    gtk_box_append(GTK_BOX(head), d.title);
    d.badge = mc2vr_badge_new();
    gtk_box_append(GTK_BOX(head), d.badge);
    gtk_box_append(GTK_BOX(box), head);
    d.kind = g::label("", "dim-label");
    gtk_label_set_wrap(GTK_LABEL(d.kind), TRUE);
    gtk_box_append(GTK_BOX(box), d.kind);
    GtkWidget *scroll = d.scroll = gtk_scrolled_window_new();   // the fields (set in _new)
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand(scroll, TRUE);
    gtk_box_append(GTK_BOX(box), scroll);
    g::set_child(GTK_WIDGET(self), box);
}

static void mc2vr_node_inspector_dispose(GObject *obj)
{
    g::clear_children(GTK_WIDGET(obj));
    G_OBJECT_CLASS(mc2vr_node_inspector_parent_class)->dispose(obj);
}

static void mc2vr_node_inspector_finalize(GObject *obj)
{
    delete MC2VR_NODE_INSPECTOR(obj)->d;
    G_OBJECT_CLASS(mc2vr_node_inspector_parent_class)->finalize(obj);
}

static void mc2vr_node_inspector_class_init(Mc2vrNodeInspectorClass *klass)
{
    G_OBJECT_CLASS(klass)->dispose = mc2vr_node_inspector_dispose;
    G_OBJECT_CLASS(klass)->finalize = mc2vr_node_inspector_finalize;
    gtk_widget_class_set_layout_manager_type(GTK_WIDGET_CLASS(klass), GTK_TYPE_BIN_LAYOUT);
    gtk_widget_class_set_css_name(GTK_WIDGET_CLASS(klass), "mc2vr-node-inspector");
}

// Content: the nodes and the fields. Selection: the new node (the field list sends the former
// one's pending change first). Preview: the previewed values (a gizmo drag; the field list keeps
// a change of its own in progress).
static void node_inspector_refresh(Mc2vrComponent *component, Mc2vrChange change)
{
    auto *self = MC2VR_NODE_INSPECTOR(component);
    NodeInspectorImpl &d = *self->d;
    if (!(change & (MC2VR_CHANGE_CONTENT | MC2VR_CHANGE_SELECTION | MC2VR_CHANGE_PREVIEW)))
        return;
    if (change & MC2VR_CHANGE_CONTENT)
        d.nodes = d.doc->model_nodes().value;
    show_node(self);
}

static void node_inspector_component_init(Mc2vrComponentInterface *iface)
{
    iface->refresh = node_inspector_refresh;
    iface->commit = [](Mc2vrComponent *c) { mc2vr_field_list_commit(MC2VR_FIELD_LIST(MC2VR_NODE_INSPECTOR(c)->d->fields)); };
}

GtkWidget *mc2vr_node_inspector_new(Document *doc)
{
    auto *self = MC2VR_NODE_INSPECTOR(g_object_new(MC2VR_TYPE_NODE_INSPECTOR, nullptr));
    self->d->doc = doc;
    self->d->fields = mc2vr_field_list_new(doc);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(self->d->scroll), self->d->fields);
    g::relay_messages(self->d->fields, GTK_WIDGET(self));
    g_signal_connect_object(self->d->fields, "open-asset", G_CALLBACK(+[](GtkWidget *, const char *id, gpointer self) {
        mc2vr_component_open_asset(MC2VR_COMPONENT(self), id);
    }), self, G_CONNECT_DEFAULT);
    g_signal_connect_object(self->d->fields, "previewing", G_CALLBACK(on_previewing), self, G_CONNECT_DEFAULT);
    node_inspector_refresh(MC2VR_COMPONENT(self), MC2VR_CHANGE_CONTENT);
    return GTK_WIDGET(self);
}
