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
#include "editor/app/modal.hpp"
#include "editor/app/pick_button.hpp"
#include "editor/model/outline.hpp"

using namespace mc2vr::editor;
namespace g = mc2vr::editor::gobj;
namespace modal = mc2vr::editor::modal;

namespace {

struct NodeInspectorImpl {
    Document *doc = nullptr;
    ModelNodes nodes;   // as of the last content refresh
    GtkWidget *title = nullptr, *badge = nullptr, *kind = nullptr, *fields = nullptr, *scroll = nullptr;
    GtkWidget *tools = nullptr, *add = nullptr, *remove = nullptr;   // Add hardpoint… / Remove hardpoint
    GtkWidget *dialog = nullptr;                                     // an open Add hardpoint dialog (weak)
    GtkWidget *attachments = nullptr, *items = nullptr;   // the lower pane (its scroll), its rows (a box)
    std::vector<NodeAttachment> listed;                   // the rows' items
    bool syncing = false;                                 // setting the checks: not the user's
    bool split_placed = false;                            // the divider's first position set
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

// One item's row: [show] [template ↗] over the row it comes from.
GtkWidget *attachment_row(Mc2vrNodeInspector *self, std::size_t i)
{
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *check = gtk_check_button_new();
    gtk_widget_set_valign(check, GTK_ALIGN_START);
    g_object_set_data(G_OBJECT(check), "index", GSIZE_TO_POINTER(i));
    g_signal_connect_object(check, "toggled", G_CALLBACK(+[](GtkCheckButton *b, Mc2vrNodeInspector *self) {
        NodeInspectorImpl &d = *self->d;
        std::size_t i = GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(b), "index"));
        if (!d.syncing && i < d.listed.size())
            d.doc->show_attachment(d.listed[i].key, gtk_check_button_get_active(b));
    }), self, G_CONNECT_DEFAULT);
    gtk_box_append(GTK_BOX(row), check);
    GtkWidget *col = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_hexpand(col, TRUE);
    GtkWidget *pick = mc2vr_pick_button_new();
    mc2vr_pick_button_set_choosable(MC2VR_PICK_BUTTON(pick), FALSE, nullptr);
    g_object_set_data(G_OBJECT(pick), "index", GSIZE_TO_POINTER(i));
    g_signal_connect_object(pick, "open", G_CALLBACK(+[](Mc2vrPickButton *b, Mc2vrNodeInspector *self) {
        NodeInspectorImpl &d = *self->d;
        std::size_t i = GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(b), "index"));
        if (i < d.listed.size() && !d.listed[i].link.empty())
            mc2vr_component_open_asset(MC2VR_COMPONENT(self), d.listed[i].link.c_str());
    }), self, G_CONNECT_DEFAULT);
    gtk_box_append(GTK_BOX(col), pick);
    GtkWidget *source = g::label("", "caption");
    gtk_widget_add_css_class(source, "dim-label");
    gtk_label_set_ellipsize(GTK_LABEL(source), PANGO_ELLIPSIZE_END);
    gtk_box_append(GTK_BOX(col), source);
    gtk_box_append(GTK_BOX(row), col);
    return row;
}

// The items docking on the node: the rows rebuilt for other items, else updated in place.
void show_attachments(Mc2vrNodeInspector *self, std::vector<NodeAttachment> items)
{
    NodeInspectorImpl &d = *self->d;
    bool same = items.size() == d.listed.size();
    for (std::size_t i = 0; same && i < items.size(); i++)
        same = items[i].key == d.listed[i].key;
    d.listed = std::move(items);
    if (!same) {
        while (GtkWidget *c = gtk_widget_get_first_child(d.items))
            gtk_box_remove(GTK_BOX(d.items), c);
        for (std::size_t i = 0; i < d.listed.size(); i++)
            gtk_box_append(GTK_BOX(d.items), attachment_row(self, i));
    }
    gtk_widget_set_visible(d.attachments, !d.listed.empty());
    d.syncing = true;
    std::size_t i = 0;
    for (GtkWidget *row = gtk_widget_get_first_child(d.items); row; row = gtk_widget_get_next_sibling(row), i++) {
        const NodeAttachment &a = d.listed[i];
        GtkWidget *check = gtk_widget_get_first_child(row);
        GtkWidget *pick = gtk_widget_get_first_child(gtk_widget_get_next_sibling(check));
        GtkWidget *source = gtk_widget_get_next_sibling(pick);
        gtk_check_button_set_active(GTK_CHECK_BUTTON(check), a.shown);
        gtk_widget_set_sensitive(check, a.drawable);
        std::string name = a.name.empty() ? a.hash : a.name;
        gtk_widget_set_tooltip_text(check, a.drawable ? "Show" : "No model to show");
        gtk_accessible_update_property(GTK_ACCESSIBLE(check), GTK_ACCESSIBLE_PROPERTY_LABEL, ("Show " + name).c_str(), -1);
        mc2vr_pick_button_set_value(MC2VR_PICK_BUTTON(pick), a.name.c_str(), a.hash.c_str(), FALSE);
        mc2vr_pick_button_set_open(MC2VR_PICK_BUTTON(pick), !a.link.empty(), "Open template");
        gtk_label_set_text(GTK_LABEL(source), a.row.c_str());
        gtk_widget_set_tooltip_text(source, a.row_tooltip.c_str());
    }
    d.syncing = false;
}

// "Add hardpoint": a name for a new hardpoint under the selected node (Document::add_hardpoint,
// which selects it); a refusal is shown in the dialog.
void add_hardpoint_dialog(Mc2vrNodeInspector *self)
{
    NodeInspectorImpl &d = *self->d;
    if (d.dialog)
        gtk_window_destroy(GTK_WINDOW(d.dialog));
    std::string parent = d.doc->selected_node();
    GtkWidget *win = gtk_window_new();
    gtk_window_set_resizable(GTK_WINDOW(win), FALSE);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    int pi = d.nodes.find(parent);
    gtk_box_append(GTK_BOX(box), g::label(("Under " + (pi >= 0 ? d.nodes.nodes[std::size_t(pi)].label : parent)).c_str(), "dim-label"));
    GtkWidget *entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry), "HP_Name");
    gtk_editable_set_width_chars(GTK_EDITABLE(entry), 32);
    gtk_entry_set_activates_default(GTK_ENTRY(entry), TRUE);
    gtk_box_append(GTK_BOX(box), entry);
    GtkWidget *error = g::label("", "error");
    gtk_label_set_wrap(GTK_LABEL(error), TRUE);
    gtk_widget_set_visible(error, FALSE);
    gtk_box_append(GTK_BOX(box), error);
    g_object_set_data(G_OBJECT(win), "entry", entry);
    g_object_set_data(G_OBJECT(win), "error", error);
    g_object_set_data(G_OBJECT(win), "inspector", self);
    g_object_set_data_full(G_OBJECT(win), "parent", g_strdup(parent.c_str()), g_free);
    modal::setup(GTK_WINDOW(win), "Add hardpoint", box, "Add", [](GtkWindow *win) {
        auto *self = static_cast<Mc2vrNodeInspector *>(g_object_get_data(G_OBJECT(win), "inspector"));
        GtkWidget *entry = GTK_WIDGET(g_object_get_data(G_OBJECT(win), "entry"));
        GtkWidget *error = GTK_WIDGET(g_object_get_data(G_OBJECT(win), "error"));
        const char *parent = static_cast<const char *>(g_object_get_data(G_OBJECT(win), "parent"));
        try {
            self->d->doc->add_hardpoint(gtk_editable_get_text(GTK_EDITABLE(entry)), parent);
            gtk_window_destroy(win);
        } catch (const std::exception &e) {
            gtk_label_set_text(GTK_LABEL(error), e.what());
            gtk_widget_set_visible(error, TRUE);
        }
    });
    modal::present(GTK_WINDOW(win), GTK_WIDGET(self));
    d.dialog = win;
    g_object_add_weak_pointer(G_OBJECT(win), reinterpret_cast<gpointer *>(&d.dialog));
}

// The selected node's header and fields; a hardpoint under a transform preview (a gizmo drag)
// shows the previewed offset / rotation.
void show_node(Mc2vrNodeInspector *self)
{
    NodeInspectorImpl &d = *self->d;
    int i = d.nodes.find(d.doc->selected_node());
    gtk_widget_set_visible(d.tools, d.doc->editable() && i >= 0);
    gtk_widget_set_visible(d.remove, i >= 0 && d.nodes.nodes[std::size_t(i)].editable);
    if (i < 0) {
        gtk_label_set_text(GTK_LABEL(d.title), d.nodes.nodes.empty() ? "No nodes" : "Select a node");
        gtk_widget_set_visible(d.badge, FALSE);
        gtk_widget_set_visible(d.kind, FALSE);
        mc2vr_field_list_set_fields(MC2VR_FIELD_LIST(d.fields), {});
        show_attachments(self, {});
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
    show_attachments(self, attachments_on(*d.doc, n.name));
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
    g::set_margins(head, 8, 6, 0);
    gtk_box_append(GTK_BOX(box), head);
    d.kind = g::label("", "dim-label");
    gtk_label_set_wrap(GTK_LABEL(d.kind), TRUE);
    g::set_margins(d.kind, 8, 0, 0);
    gtk_box_append(GTK_BOX(box), d.kind);
    // structure edits on the selected node (an editable document's)
    d.tools = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    g::set_margins(d.tools, 8, 0, 0);
    d.add = gtk_button_new_with_label("Add hardpoint…");
    gtk_widget_set_tooltip_text(d.add, "A new hardpoint under this node, in this file");
    g_signal_connect_object(d.add, "clicked", G_CALLBACK(+[](GtkButton *, Mc2vrNodeInspector *self) {
        mc2vr_field_list_commit(MC2VR_FIELD_LIST(self->d->fields));
        add_hardpoint_dialog(self);
    }), self, G_CONNECT_DEFAULT);
    gtk_box_append(GTK_BOX(d.tools), d.add);
    d.remove = gtk_button_new_with_label("Remove hardpoint");
    gtk_widget_set_tooltip_text(d.remove, "Delete this hardpoint from this file");
    g_signal_connect_object(d.remove, "clicked", G_CALLBACK(+[](GtkButton *, Mc2vrNodeInspector *self) {
        NodeInspectorImpl &d = *self->d;
        mc2vr_field_list_commit(MC2VR_FIELD_LIST(d.fields));
        try {
            d.doc->remove_hardpoint(d.doc->selected_node());
        } catch (const std::exception &e) {
            mc2vr_component_message(MC2VR_COMPONENT(self), e.what());
        }
    }), self, G_CONNECT_DEFAULT);
    gtk_box_append(GTK_BOX(d.tools), d.remove);
    gtk_widget_set_visible(d.tools, FALSE);
    gtk_box_append(GTK_BOX(box), d.tools);
    // fields above, attachments below, a divider between (the attachments pane hidden when there
    // are none); first placed at 60 % once the attachments show at a known height, then it stays
    // where the user puts it across nodes. The paned spans the inspector edge to edge (the
    // divider's line unbroken), the panel padding on the content inside each scrolled window.
    GtkWidget *scroll = d.scroll = gtk_scrolled_window_new();   // the fields (set in _new)
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    GtkWidget *section = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    g::set_margins(section, 8, 6, 6);
    gtk_box_append(GTK_BOX(section), g::label("Attachments", "heading"));
    d.items = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_box_append(GTK_BOX(section), d.items);
    d.attachments = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(d.attachments), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(d.attachments), section);
    gtk_widget_set_visible(d.attachments, FALSE);
    GtkWidget *split = gtk_paned_new(GTK_ORIENTATION_VERTICAL);
    gtk_paned_set_start_child(GTK_PANED(split), scroll);
    gtk_paned_set_end_child(GTK_PANED(split), d.attachments);
    gtk_paned_set_resize_start_child(GTK_PANED(split), TRUE);
    gtk_paned_set_resize_end_child(GTK_PANED(split), FALSE);
    gtk_paned_set_shrink_start_child(GTK_PANED(split), FALSE);
    gtk_paned_set_shrink_end_child(GTK_PANED(split), FALSE);
    gtk_widget_set_vexpand(split, TRUE);
    g_signal_connect_object(split, "notify::max-position", G_CALLBACK(+[](GtkPaned *p, GParamSpec *, Mc2vrNodeInspector *self) {
        NodeInspectorImpl &d = *self->d;
        int max = 0;
        g_object_get(p, "max-position", &max, nullptr);
        if (d.split_placed || !gtk_widget_get_visible(d.attachments) || max <= 0)
            return;
        d.split_placed = true;
        gtk_paned_set_position(p, max * 3 / 5);
    }), self, G_CONNECT_DEFAULT);
    gtk_box_append(GTK_BOX(box), split);
    g::set_child(GTK_WIDGET(self), box);
}

static void mc2vr_node_inspector_dispose(GObject *obj)
{
    if (GtkWidget *w = MC2VR_NODE_INSPECTOR(obj)->d->dialog)
        gtk_window_destroy(GTK_WINDOW(w));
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
    g::set_margins(self->d->fields, 8, 0, 6);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(self->d->scroll), self->d->fields);
    g::relay_messages(self->d->fields, GTK_WIDGET(self));
    g_signal_connect_object(self->d->fields, "open-asset", G_CALLBACK(+[](GtkWidget *, const char *id, gpointer self) {
        mc2vr_component_open_asset(MC2VR_COMPONENT(self), id);
    }), self, G_CONNECT_DEFAULT);
    g_signal_connect_object(self->d->fields, "previewing", G_CALLBACK(on_previewing), self, G_CONNECT_DEFAULT);
    node_inspector_refresh(MC2VR_COMPONENT(self), MC2VR_CHANGE_CONTENT);
    return GTK_WIDGET(self);
}
