#include "editor/app/properties_panel.hpp"

#include <map>
#include <set>
#include <string>
#include <vector>

#include "editor/app/component.hpp"
#include "editor/app/gobject_util.hpp"
#include "editor/app/property_item.hpp"

using namespace mc2vr::editor;
namespace g = mc2vr::editor::gobj;

namespace {

struct PropertiesImpl {
    Document *doc = nullptr;
    GtkWidget *search = nullptr, *error = nullptr, *view = nullptr;
    GListStore *roots = nullptr;        // the top-level items (owned by the tree model)
    GtkTreeListModel *tree = nullptr;   // owned by the selection model, owned by the view
    std::map<KeyPath, bool> expanded;   // the user's choice per table (default: expanded iff it holds an edit)
    bool filtering = false;             // a filter shows every match expanded
    bool applying = false;              // setting the expansion: not the user's choice
    guint expand_idle = 0;
};

}  // namespace

struct _Mc2vrPropertiesPanel {
    GtkWidget parent_instance;
    PropertiesImpl *d;
};

static void properties_component_init(Mc2vrComponentInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(Mc2vrPropertiesPanel, mc2vr_properties_panel, GTK_TYPE_WIDGET,
                              G_IMPLEMENT_INTERFACE(MC2VR_TYPE_COMPONENT, properties_component_init))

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

// The resolved rows as a tree (from the depth-first flat rows).
struct Node {
    const PropertyRow *row;
    std::vector<Node> kids;
};

std::vector<Node> tree_of(const std::vector<PropertyRow> &rows)
{
    std::vector<Node> top;
    std::vector<std::vector<Node> *> levels = {&top};
    for (const PropertyRow &r : rows) {
        std::size_t depth = std::size_t(std::max(r.depth, 0));
        if (depth >= levels.size())
            depth = levels.size() - 1;   // a row deeper than its table: keep it at the deepest level
        levels.resize(depth + 1);
        levels.back()->push_back({&r, {}});
        if (r.table)
            levels.push_back(&levels.back()->back().kids);
    }
    return top;
}

Mc2vrPropertyItem *item_at(GListStore *store, guint i)
{
    auto *it = MC2VR_PROPERTY_ITEM(g_list_model_get_item(G_LIST_MODEL(store), i));
    g_object_unref(it);   // the store keeps it
    return it;
}

bool same_key(Mc2vrPropertyItem *it, const PropertyRow &r)
{
    const PropertyRow &have = mc2vr_property_item_get_row(it);
    return have.table == r.table && have.path == r.path;
}

// Makes `store` hold `nodes` in order: kept items updated in place (their children likewise),
// missing ones inserted, the rest removed, in as few splices as possible.
void reconcile(GListStore *store, const std::vector<Node> &nodes)
{
    GListModel *m = G_LIST_MODEL(store);
    std::set<std::pair<KeyPath, bool>> wanted;
    for (const Node &n : nodes)
        wanted.insert({n.row->path, n.row->table});
    // drop what goes (runs of removals from the end)
    for (guint i = g_list_model_get_n_items(m); i > 0;) {
        guint end = i;
        while (i > 0) {
            const PropertyRow &r = mc2vr_property_item_get_row(item_at(store, i - 1));
            if (wanted.count({r.path, r.table}))
                break;
            i--;
        }
        if (i < end)
            g_list_store_splice(store, i, end - i, nullptr, 0);
        else
            i--;
    }
    // insert / move into order; new items are inserted in runs
    std::vector<gpointer> run;
    guint pos = 0;
    auto flush = [&] {
        if (run.empty())
            return;
        g_list_store_splice(store, pos, 0, run.data(), guint(run.size()));
        pos += guint(run.size());
        for (gpointer p : run)
            g_object_unref(p);
        run.clear();
    };
    for (const Node &n : nodes) {
        Mc2vrPropertyItem *it = nullptr;
        if (pos < g_list_model_get_n_items(m) && same_key(item_at(store, pos), *n.row)) {
            flush();
            it = item_at(store, pos);
            pos++;
        } else {
            // out of order (rare: a key removed and set again moves to the end), or new
            guint found = G_MAXUINT;
            for (guint j = pos; j < g_list_model_get_n_items(m); j++)
                if (same_key(item_at(store, j), *n.row)) {
                    found = j;
                    break;
                }
            if (found != G_MAXUINT) {
                found += guint(run.size());   // the run goes in before it
                flush();
                it = MC2VR_PROPERTY_ITEM(g_list_model_get_item(m, found));
                g_list_store_remove(store, found);
                g_list_store_insert(store, pos, it);
                g_object_unref(it);
                pos++;
            } else {
                it = mc2vr_property_item_new(*n.row);
                run.push_back(it);
            }
        }
        mc2vr_property_item_update(it, *n.row);
        if (GListStore *kids = mc2vr_property_item_get_children(it))
            reconcile(kids, n.kids);
    }
    flush();
}

// The expansion: the user's choice per table, else expanded iff it holds an edit; a filter
// expands everything. Rows appear as their parents expand (the count grows during the walk).
void apply_expansion(Mc2vrPropertiesPanel *self)
{
    PropertiesImpl &d = *self->d;
    d.applying = true;
    for (guint i = 0; i < g_list_model_get_n_items(G_LIST_MODEL(d.tree)); i++) {
        GtkTreeListRow *row = gtk_tree_list_model_get_row(d.tree, i);
        if (!row)
            continue;
        auto *it = MC2VR_PROPERTY_ITEM(gtk_tree_list_row_get_item(row));
        const PropertyRow &r = mc2vr_property_item_get_row(it);
        if (r.table) {
            bool want = r.overridden;
            if (d.filtering)
                want = true;
            else if (auto e = d.expanded.find(r.path); e != d.expanded.end())
                want = e->second;
            if (bool(gtk_tree_list_row_get_expanded(row)) != want)
                gtk_tree_list_row_set_expanded(row, want);
        }
        g_object_unref(it);
        g_object_unref(row);
    }
    d.applying = false;
}

void queue_expansion(Mc2vrPropertiesPanel *self)
{
    if (self->d->expand_idle)
        return;
    self->d->expand_idle = g_idle_add(+[](gpointer p) -> gboolean {
        auto *self = MC2VR_PROPERTIES_PANEL(p);
        self->d->expand_idle = 0;
        apply_expansion(self);
        return G_SOURCE_REMOVE;
    }, self);
}

GListModel *children_of(gpointer item, gpointer user)
{
    GListStore *kids = mc2vr_property_item_get_children(MC2VR_PROPERTY_ITEM(item));
    if (!kids)
        return nullptr;
    queue_expansion(MC2VR_PROPERTIES_PANEL(user));   // the new rows' own expansion
    return G_LIST_MODEL(g_object_ref(kids));
}

void sync_panel(Mc2vrPropertiesPanel *self)
{
    PropertiesImpl &d = *self->d;
    std::string filter = gtk_editable_get_text(GTK_EDITABLE(d.search));
    std::vector<PropertyRow> rows = filter_properties(d.doc->properties(), filter);
    const std::string &err = d.doc->error();
    gtk_label_set_text(GTK_LABEL(d.error), ("Doesn't resolve: " + err).c_str());
    gtk_widget_set_visible(d.error, !err.empty());
    d.filtering = !filter.empty();
    reconcile(d.roots, tree_of(rows));
    apply_expansion(self);
}

// ---- rows --------------------------------------------------------------------------------------
// A row: expander > [name, value label | entry, reset, source]. The widgets of a list item are
// found from the entry / button through the GtkListItem set on them.

struct RowWidgets {
    GtkWidget *name, *value, *entry, *link, *reset, *source;
};

RowWidgets row_widgets(GtkListItem *li)
{
    GtkWidget *box = gtk_tree_expander_get_child(GTK_TREE_EXPANDER(gtk_list_item_get_child(li)));
    RowWidgets w;
    w.name = gtk_widget_get_first_child(box);
    w.value = gtk_widget_get_next_sibling(w.name);
    w.entry = gtk_widget_get_next_sibling(w.value);
    w.link = gtk_widget_get_next_sibling(w.entry);
    w.reset = gtk_widget_get_next_sibling(w.link);
    w.source = gtk_widget_get_next_sibling(w.reset);
    return w;
}

Mc2vrPropertyItem *list_item_property(GtkListItem *li)
{
    auto *row = GTK_TREE_LIST_ROW(gtk_list_item_get_item(li));
    if (!row)
        return nullptr;
    auto *it = MC2VR_PROPERTY_ITEM(gtk_tree_list_row_get_item(row));
    g_object_unref(it);   // the row keeps it
    return it;
}

GtkListItem *owner(GtkWidget *w)
{
    return GTK_LIST_ITEM(g_object_get_data(G_OBJECT(w), "list-item"));
}

Mc2vrPropertiesPanel *panel_of(GtkWidget *w)
{
    return MC2VR_PROPERTIES_PANEL(gtk_widget_get_ancestor(w, MC2VR_TYPE_PROPERTIES_PANEL));
}

bool entry_edited(GtkWidget *entry)
{
    return g_object_get_data(G_OBJECT(entry), "edited") != nullptr;
}

void set_entry_edited(GtkWidget *entry, bool on)
{
    g_object_set_data(G_OBJECT(entry), "edited", on ? GINT_TO_POINTER(1) : nullptr);
}

// The row's widgets from its item (an entry being typed in keeps its text).
void sync_row(GtkListItem *li)
{
    Mc2vrPropertyItem *it = list_item_property(li);
    if (!it)
        return;
    const PropertyRow &r = mc2vr_property_item_get_row(it);
    RowWidgets w = row_widgets(li);
    const char *oc = origin_class(r.origin);
    const char *name_classes[] = {"prop-name", oc, nullptr};
    gtk_widget_set_css_classes(w.name, name_classes);
    gtk_label_set_text(GTK_LABEL(w.name), (r.name + (r.rows ? " [rows]" : "")).c_str());
    bool entry = !r.table && r.editable;
    gtk_widget_set_visible(w.value, !entry);
    gtk_widget_set_visible(w.entry, entry);
    gtk_label_set_text(GTK_LABEL(w.value), (r.display.empty() ? r.value : r.display).c_str());
    // an entry shows the TOML value; the named form goes to its tooltip
    gtk_widget_set_tooltip_text(w.entry, ((r.display.empty() ? "" : r.display + "\n") +
                                          "Enter: set in this file (a TOML value); leaving the field drops the typing").c_str());
    gtk_widget_set_visible(w.link, !r.link.empty());
    gtk_widget_set_tooltip_text(w.link, ("Open " + r.link).c_str());
    if (entry && !entry_edited(w.entry)) {
        g_object_set_data(G_OBJECT(w.entry), "syncing", GINT_TO_POINTER(1));
        gtk_editable_set_text(GTK_EDITABLE(w.entry), r.value.c_str());
        g_object_set_data(G_OBJECT(w.entry), "syncing", nullptr);
    }
    gtk_widget_set_visible(w.reset, entry && r.origin == Origin::ThisLayer && r.path.size() > 1);
    const char *source_classes[] = {"dim", oc, nullptr};
    gtk_widget_set_css_classes(w.source, source_classes);
    // short: "stock", "this file", a fragment's / parent's file stem; the full source in the tooltip
    std::string src = r.origin == Origin::Stock || r.origin == Origin::ThisLayer ? origin_name(r.origin) : r.source;
    if (r.origin == Origin::Fragment || r.origin == Origin::Parent) {
        src = src.substr(src.rfind('/') + 1);
        if (src.size() > 5 && src.compare(src.size() - 5, 5, ".toml") == 0)
            src.resize(src.size() - 5);
    }
    gtk_label_set_text(GTK_LABEL(w.source), src.c_str());
    gtk_widget_set_tooltip_text(w.source, (std::string(origin_name(r.origin)) + ": " + r.source).c_str());
}

void on_entry_changed(GtkEditable *e, gpointer)
{
    if (!g_object_get_data(G_OBJECT(e), "syncing"))
        set_entry_edited(GTK_WIDGET(e), true);
}

void on_entry_activate(GtkEntry *e, gpointer)
{
    Mc2vrPropertyItem *it = list_item_property(owner(GTK_WIDGET(e)));
    Mc2vrPropertiesPanel *self = panel_of(GTK_WIDGET(e));
    if (!it || !self || !self->d->doc)
        return;
    try {
        set_entry_edited(GTK_WIDGET(e), false);   // the refresh shows the value as set
        self->d->doc->set_property(mc2vr_property_item_get_path(it), gtk_editable_get_text(GTK_EDITABLE(e)));
    } catch (const std::exception &ex) {
        set_entry_edited(GTK_WIDGET(e), true);
        mc2vr_component_message(MC2VR_COMPONENT(self), (std::string("not set: ") + ex.what()).c_str());
    }
}

// leaving the entry drops what was typed and not set
void on_entry_leave(GtkEventControllerFocus *fc, gpointer)
{
    GtkWidget *e = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(fc));
    if (!entry_edited(e))
        return;
    set_entry_edited(e, false);
    sync_row(owner(e));
}

void on_reset_clicked(GtkButton *b, gpointer)
{
    Mc2vrPropertyItem *it = list_item_property(owner(GTK_WIDGET(b)));
    Mc2vrPropertiesPanel *self = panel_of(GTK_WIDGET(b));
    if (it && self && self->d->doc)
        self->d->doc->reset_property(mc2vr_property_item_get_path(it));
}

void row_setup(GtkSignalListItemFactory *, GtkListItem *li, gpointer)
{
    GtkWidget *exp = gtk_tree_expander_new();
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_margin_end(box, 12);   // clear of the overlay scrollbar
    GtkWidget *name = g::label("", "prop-name");
    gtk_box_append(GTK_BOX(box), name);
    GtkWidget *value = g::label("", "prop-value");
    gtk_label_set_selectable(GTK_LABEL(value), TRUE);
    gtk_label_set_ellipsize(GTK_LABEL(value), PANGO_ELLIPSIZE_END);
    gtk_widget_set_hexpand(value, TRUE);
    gtk_box_append(GTK_BOX(box), value);
    GtkWidget *entry = gtk_entry_new();
    gtk_editable_set_width_chars(GTK_EDITABLE(entry), 18);
    gtk_widget_set_hexpand(entry, TRUE);
    gtk_widget_add_css_class(entry, "prop-value");
    g_signal_connect(entry, "changed", G_CALLBACK(on_entry_changed), nullptr);
    g_signal_connect(entry, "activate", G_CALLBACK(on_entry_activate), nullptr);
    GtkEventController *focus = gtk_event_controller_focus_new();
    g_signal_connect(focus, "leave", G_CALLBACK(on_entry_leave), nullptr);
    gtk_widget_add_controller(entry, focus);
    gtk_box_append(GTK_BOX(box), entry);
    // a value referencing another asset: open it (our override, else the stock one)
    GtkWidget *link = gtk_button_new_from_icon_name("go-next-symbolic");
    gtk_button_set_has_frame(GTK_BUTTON(link), FALSE);
    g_signal_connect(link, "clicked", G_CALLBACK(+[](GtkButton *b, gpointer) {
        Mc2vrPropertyItem *it = list_item_property(owner(GTK_WIDGET(b)));
        Mc2vrPropertiesPanel *self = panel_of(GTK_WIDGET(b));
        if (it && self)
            mc2vr_component_open_asset(MC2VR_COMPONENT(self), mc2vr_property_item_get_row(it).link.c_str());
    }), nullptr);
    gtk_box_append(GTK_BOX(box), link);
    GtkWidget *reset = gtk_button_new_from_icon_name("edit-undo-symbolic");
    gtk_button_set_has_frame(GTK_BUTTON(reset), FALSE);
    gtk_widget_set_tooltip_text(reset, "Remove from this file (inherit it again)");
    g_signal_connect(reset, "clicked", G_CALLBACK(on_reset_clicked), nullptr);
    gtk_box_append(GTK_BOX(box), reset);
    gtk_box_append(GTK_BOX(box), g::label("", "dim"));
    gtk_tree_expander_set_child(GTK_TREE_EXPANDER(exp), box);
    gtk_list_item_set_child(li, exp);
    gtk_list_item_set_activatable(li, FALSE);
    for (GtkWidget *w : {entry, link, reset})
        g_object_set_data(G_OBJECT(w), "list-item", li);
}

void row_bind(GtkSignalListItemFactory *, GtkListItem *li, gpointer user)
{
    auto *self = MC2VR_PROPERTIES_PANEL(user);
    auto *row = GTK_TREE_LIST_ROW(gtk_list_item_get_item(li));
    gtk_tree_expander_set_list_row(GTK_TREE_EXPANDER(gtk_list_item_get_child(li)), row);
    set_entry_edited(row_widgets(li).entry, false);
    Mc2vrPropertyItem *it = list_item_property(li);
    gulong item_handler = g_signal_connect_swapped(it, "notify", G_CALLBACK(sync_row), li);
    // the user's expand / collapse is remembered per key path
    gulong row_handler = g_signal_connect(row, "notify::expanded", G_CALLBACK(+[](GtkTreeListRow *row, GParamSpec *,
                                                                                  gpointer p) {
        auto *self = MC2VR_PROPERTIES_PANEL(p);
        if (self->d->applying || self->d->filtering)
            return;
        auto *it = MC2VR_PROPERTY_ITEM(gtk_tree_list_row_get_item(row));
        self->d->expanded[mc2vr_property_item_get_path(it)] = gtk_tree_list_row_get_expanded(row);
        g_object_unref(it);
    }), self);
    g_object_set_data(G_OBJECT(li), "item-handler", GSIZE_TO_POINTER(item_handler));
    g_object_set_data(G_OBJECT(li), "row-handler", GSIZE_TO_POINTER(row_handler));
    sync_row(li);
}

void row_unbind(GtkSignalListItemFactory *, GtkListItem *li, gpointer)
{
    auto *row = GTK_TREE_LIST_ROW(gtk_list_item_get_item(li));
    if (Mc2vrPropertyItem *it = list_item_property(li))
        g_signal_handler_disconnect(it, GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(li), "item-handler")));
    if (row)
        g_signal_handler_disconnect(row, GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(li), "row-handler")));
    gtk_tree_expander_set_list_row(GTK_TREE_EXPANDER(gtk_list_item_get_child(li)), nullptr);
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
    gtk_search_entry_set_placeholder_text(GTK_SEARCH_ENTRY(d.search), "Filter keys and values");
    g_signal_connect_swapped(d.search, "search-changed", G_CALLBACK(sync_panel), self);
    gtk_box_append(GTK_BOX(box), d.search);
    d.error = g::label("");
    gtk_label_set_wrap(GTK_LABEL(d.error), TRUE);
    gtk_widget_set_visible(d.error, FALSE);
    gtk_box_append(GTK_BOX(box), d.error);

    d.roots = g_list_store_new(MC2VR_TYPE_PROPERTY_ITEM);
    d.tree = gtk_tree_list_model_new(G_LIST_MODEL(d.roots), FALSE, FALSE, children_of, self, nullptr);
    GtkNoSelection *sel = gtk_no_selection_new(G_LIST_MODEL(d.tree));
    GtkListItemFactory *f = gtk_signal_list_item_factory_new();
    g_signal_connect(f, "setup", G_CALLBACK(row_setup), self);
    g_signal_connect(f, "bind", G_CALLBACK(row_bind), self);
    g_signal_connect(f, "unbind", G_CALLBACK(row_unbind), self);
    d.view = gtk_list_view_new(GTK_SELECTION_MODEL(sel), f);
    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), d.view);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand(scroll, TRUE);
    gtk_box_append(GTK_BOX(box), scroll);
    g::set_child(GTK_WIDGET(self), box);
}

static void mc2vr_properties_panel_dispose(GObject *obj)
{
    PropertiesImpl &d = *MC2VR_PROPERTIES_PANEL(obj)->d;
    if (d.expand_idle) {
        g_source_remove(d.expand_idle);
        d.expand_idle = 0;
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
}

namespace {

// The selected record's table (`nodes.<name>`) expanded and scrolled to, if it's shown.
void reveal_selection(Mc2vrPropertiesPanel *self)
{
    PropertiesImpl &d = *self->d;
    const std::string &sel = d.doc->selected_record();
    if (sel.empty())
        return;
    KeyPath want = {"nodes", sel};
    d.expanded[{"nodes"}] = true;
    d.expanded[want] = true;
    apply_expansion(self);
    for (guint i = 0; i < g_list_model_get_n_items(G_LIST_MODEL(d.tree)); i++) {
        GtkTreeListRow *row = gtk_tree_list_model_get_row(d.tree, i);
        if (!row)
            continue;
        auto *it = MC2VR_PROPERTY_ITEM(gtk_tree_list_row_get_item(row));
        bool hit = mc2vr_property_item_get_path(it) == want;
        g_object_unref(it);
        g_object_unref(row);
        if (hit) {
#if GTK_CHECK_VERSION(4, 12, 0)
            gtk_list_view_scroll_to(GTK_LIST_VIEW(d.view), i, GTK_LIST_SCROLL_NONE, nullptr);
#endif
            return;
        }
    }
}

}  // namespace

// content: the resolved keys; selection: the selected record's table revealed (a preview doesn't
// change the resolved keys)
static void properties_refresh(Mc2vrComponent *component, Mc2vrChange change)
{
    auto *self = MC2VR_PROPERTIES_PANEL(component);
    if (change & MC2VR_CHANGE_CONTENT)
        sync_panel(self);
    if (change & MC2VR_CHANGE_SELECTION)
        reveal_selection(self);
}

static void properties_component_init(Mc2vrComponentInterface *iface)
{
    iface->refresh = properties_refresh;
}

GtkWidget *mc2vr_properties_panel_new(Document *doc)
{
    auto *self = MC2VR_PROPERTIES_PANEL(g_object_new(MC2VR_TYPE_PROPERTIES_PANEL, nullptr));
    self->d->doc = doc;
    sync_panel(self);
    return GTK_WIDGET(self);
}
