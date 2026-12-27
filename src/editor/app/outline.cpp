#include "editor/app/outline.hpp"

#include <set>
#include <string>
#include <utility>
#include <vector>

#include "editor/app/component.hpp"
#include "editor/app/badge.hpp"
#include "editor/app/gobject_util.hpp"
#include "editor/app/outline_item.hpp"

using namespace mc2vr::editor;
namespace g = mc2vr::editor::gobj;

namespace {

struct OutlineImpl {
    Document *doc = nullptr;
    OutlineSource source;
    bool follow = false;
    GtkWidget *search = nullptr, *error = nullptr, *empty = nullptr, *view = nullptr;
    GListStore *roots = nullptr;          // owned by the tree model
    GtkTreeListModel *tree = nullptr;     // owned by the selection model
    GtkSingleSelection *sel = nullptr;    // owned by the view
    std::vector<OutlineEntry> shown;      // the filtered entries
    std::vector<std::pair<std::string, int>> shape;   // shown's keys depth-first, with depth
    std::set<std::string> collapsed;      // the user's collapsed rows (rows start expanded)
    std::string selected;
    bool filled = false, filtering = false;
    bool applying = false;                // setting the selection / expansion: not the user's
};

enum { PROP_0, PROP_SELECTED, PROP_FOLLOW_DOCUMENT, N_PROPS };
GParamSpec *props[N_PROPS];
guint activated_signal;

}  // namespace

struct _Mc2vrOutline {
    GtkWidget parent_instance;
    OutlineImpl *d;
};

static void outline_component_init(Mc2vrComponentInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(Mc2vrOutline, mc2vr_outline, GTK_TYPE_WIDGET,
                              G_IMPLEMENT_INTERFACE(MC2VR_TYPE_COMPONENT, outline_component_init))

namespace {

void shape_of(const std::vector<OutlineEntry> &es, int depth, std::vector<std::pair<std::string, int>> &out)
{
    for (const OutlineEntry &e : es) {
        out.push_back({e.key, depth});
        shape_of(e.children, depth + 1, out);
    }
}

Mc2vrOutlineItem *row_item(GtkTreeListRow *row)
{
    auto *it = MC2VR_OUTLINE_ITEM(gtk_tree_list_row_get_item(row));
    g_object_unref(it);   // the row keeps it
    return it;
}

// The row index of a key among the shown rows, G_MAXUINT if not shown.
guint row_of(OutlineImpl &d, const std::string &key)
{
    for (guint i = 0; i < g_list_model_get_n_items(G_LIST_MODEL(d.tree)); i++) {
        GtkTreeListRow *row = gtk_tree_list_model_get_row(d.tree, i);
        bool hit = row && mc2vr_outline_item_get_entry(row_item(row)).key == key;
        if (row)
            g_object_unref(row);
        if (hit)
            return i;
    }
    return G_MAXUINT;
}

// The selected key's row selected (its ancestors expanded) and scrolled to; none if not shown.
void apply_selection(Mc2vrOutline *self)
{
    OutlineImpl &d = *self->d;
    d.applying = true;
    std::vector<std::string> path = outline_path(d.shown, d.selected);
    for (std::size_t k = 0; k + 1 < path.size(); k++)
        if (guint i = row_of(d, path[k]); i != G_MAXUINT) {
            GtkTreeListRow *row = gtk_tree_list_model_get_row(d.tree, i);
            gtk_tree_list_row_set_expanded(row, TRUE);
            g_object_unref(row);
        }
    guint i = path.empty() ? G_MAXUINT : row_of(d, d.selected);
    if (i == G_MAXUINT) {
        gtk_single_selection_set_selected(d.sel, GTK_INVALID_LIST_POSITION);
    } else if (gtk_single_selection_get_selected(d.sel) != i) {
        gtk_single_selection_set_selected(d.sel, i);
        gtk_list_view_scroll_to(GTK_LIST_VIEW(d.view), i, GTK_LIST_SCROLL_NONE, nullptr);
    }
    d.applying = false;
}

void sync_outline(Mc2vrOutline *self)
{
    OutlineImpl &d = *self->d;
    Outline listed = d.source(*d.doc);
    const std::vector<OutlineEntry> &all = listed.value;
    const std::string &err = listed.error;
    gtk_label_set_text(GTK_LABEL(d.error), ("Doesn't resolve: " + err).c_str());
    gtk_widget_set_visible(d.error, !err.empty());
    gtk_widget_set_visible(d.empty, err.empty() && all.empty());
    std::string filter = gtk_editable_get_text(GTK_EDITABLE(d.search));
    bool was_filtering = d.filtering;
    d.filtering = !filter.empty();
    d.shown = filter_outline(all, filter);
    std::vector<std::pair<std::string, int>> shape;
    shape_of(d.shown, 0, shape);
    d.applying = true;
    if (d.filled && shape == d.shape) {
        // the same rows: their state in place
        for (guint i = 0; i < d.shown.size(); i++) {
            auto *it = MC2VR_OUTLINE_ITEM(g_list_model_get_item(G_LIST_MODEL(d.roots), i));
            mc2vr_outline_item_update(it, d.shown[i]);
            g_object_unref(it);
        }
    } else {
        // the user's collapsed rows (shown ones; not while a filter expands everything)
        if (d.filled && !was_filtering)
            for (guint i = 0; i < g_list_model_get_n_items(G_LIST_MODEL(d.tree)); i++) {
                GtkTreeListRow *row = gtk_tree_list_model_get_row(d.tree, i);
                if (!row)
                    continue;
                const std::string &key = mc2vr_outline_item_get_entry(row_item(row)).key;
                if (gtk_tree_list_row_is_expandable(row) && !gtk_tree_list_row_get_expanded(row))
                    d.collapsed.insert(key);
                else
                    d.collapsed.erase(key);
                g_object_unref(row);
            }
        std::vector<gpointer> items;
        for (const OutlineEntry &e : d.shown)
            items.push_back(mc2vr_outline_item_new(e));
        g_list_store_splice(d.roots, 0, g_list_model_get_n_items(G_LIST_MODEL(d.roots)), items.data(),
                            guint(items.size()));
        for (gpointer p : items)
            g_object_unref(p);
        d.shape = std::move(shape);
        d.filled = true;
        // rows come expanded (autoexpand); the user's collapsed ones collapse again
        if (!d.filtering)
            for (guint i = 0; i < g_list_model_get_n_items(G_LIST_MODEL(d.tree)); i++) {
                GtkTreeListRow *row = gtk_tree_list_model_get_row(d.tree, i);
                if (!row)
                    continue;
                if (gtk_tree_list_row_get_expanded(row) && d.collapsed.count(mc2vr_outline_item_get_entry(row_item(row)).key))
                    gtk_tree_list_row_set_expanded(row, FALSE);
                g_object_unref(row);
            }
    }
    d.applying = false;
    apply_selection(self);
}

GListModel *children_of(gpointer item, gpointer)
{
    GListStore *kids = mc2vr_outline_item_get_children(MC2VR_OUTLINE_ITEM(item));
    return kids ? G_LIST_MODEL(g_object_ref(kids)) : nullptr;
}

void on_selected(GtkSingleSelection *sel, GParamSpec *, Mc2vrOutline *self)
{
    OutlineImpl &d = *self->d;
    if (d.applying)
        return;
    auto *row = GTK_TREE_LIST_ROW(gtk_single_selection_get_selected_item(sel));
    if (!row)
        return;   // unselected by a rebuild: the key stays
    std::string key = mc2vr_outline_item_get_entry(row_item(row)).key;
    if (key == d.selected)
        return;
    d.selected = key;
    g_object_notify_by_pspec(G_OBJECT(self), props[PROP_SELECTED]);
    if (d.follow && d.doc)
        d.doc->select_node(key);
}

// ---- rows: expander > [icon, label, detail, marker, badge] -------------------------------------

void sync_row(GtkListItem *li)
{
    auto *row = GTK_TREE_LIST_ROW(gtk_list_item_get_item(li));
    if (!row)
        return;
    const OutlineEntry &e = mc2vr_outline_item_get_entry(row_item(row));
    GtkWidget *box = gtk_tree_expander_get_child(GTK_TREE_EXPANDER(gtk_list_item_get_child(li)));
    GtkWidget *icon = gtk_widget_get_first_child(box);
    GtkWidget *label = gtk_widget_get_next_sibling(icon);
    GtkWidget *detail = gtk_widget_get_next_sibling(label);
    GtkWidget *marker = gtk_widget_get_next_sibling(detail);
    GtkWidget *badge = gtk_widget_get_next_sibling(marker);
    gtk_image_set_from_icon_name(GTK_IMAGE(icon), e.icon.empty() ? nullptr : e.icon.c_str());
    gtk_widget_set_visible(icon, !e.icon.empty());
    gtk_label_set_text(GTK_LABEL(label), e.label.c_str());
    gtk_widget_set_tooltip_text(label, e.label.c_str());
    gtk_label_set_text(GTK_LABEL(detail), e.detail.c_str());
    gtk_widget_set_visible(detail, !e.detail.empty());
    gtk_image_set_from_icon_name(GTK_IMAGE(marker), e.marker.empty() ? nullptr : e.marker.c_str());
    gtk_widget_set_tooltip_text(marker, e.marker_tooltip.empty() ? nullptr : e.marker_tooltip.c_str());
    gtk_widget_set_visible(marker, !e.marker.empty());
    mc2vr_badge_set(badge, e.origin, e.source);
}

void row_setup(GtkSignalListItemFactory *, GtkListItem *li, gpointer)
{
    GtkWidget *exp = gtk_tree_expander_new();
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_margin_end(box, 12);   // clear of the overlay scrollbar
    gtk_box_append(GTK_BOX(box), gtk_image_new());
    GtkWidget *label = g::label("", "monospace");
    gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
    gtk_widget_set_hexpand(label, TRUE);
    gtk_box_append(GTK_BOX(box), label);
    gtk_box_append(GTK_BOX(box), g::label("", "dim-label"));
    GtkWidget *marker = gtk_image_new();
    gtk_widget_add_css_class(marker, "dim-label");
    gtk_box_append(GTK_BOX(box), marker);
    gtk_box_append(GTK_BOX(box), mc2vr_badge_new());
    gtk_tree_expander_set_child(GTK_TREE_EXPANDER(exp), box);
    gtk_list_item_set_child(li, exp);
}

void row_bind(GtkSignalListItemFactory *, GtkListItem *li, gpointer)
{
    auto *row = GTK_TREE_LIST_ROW(gtk_list_item_get_item(li));
    gtk_tree_expander_set_list_row(GTK_TREE_EXPANDER(gtk_list_item_get_child(li)), row);
    gulong h = g_signal_connect_swapped(row_item(row), "notify", G_CALLBACK(sync_row), li);
    g_object_set_data(G_OBJECT(li), "item-handler", GSIZE_TO_POINTER(h));
    sync_row(li);
}

void row_unbind(GtkSignalListItemFactory *, GtkListItem *li, gpointer)
{
    if (auto *row = GTK_TREE_LIST_ROW(gtk_list_item_get_item(li)))
        g_signal_handler_disconnect(row_item(row), GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(li), "item-handler")));
    gtk_tree_expander_set_list_row(GTK_TREE_EXPANDER(gtk_list_item_get_child(li)), nullptr);
}

}  // namespace

static void mc2vr_outline_init(Mc2vrOutline *self)
{
    self->d = new OutlineImpl;
    OutlineImpl &d = *self->d;
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    d.search = gtk_search_entry_new();
    g_signal_connect_swapped(d.search, "search-changed", G_CALLBACK(+[](Mc2vrOutline *self) {
        if (self->d->doc)
            sync_outline(self);
    }), self);
    gtk_box_append(GTK_BOX(box), d.search);
    d.error = g::label("");
    gtk_label_set_wrap(GTK_LABEL(d.error), TRUE);
    gtk_widget_set_visible(d.error, FALSE);
    gtk_box_append(GTK_BOX(box), d.error);
    d.empty = g::label("(none)", "dim-label");
    gtk_widget_set_visible(d.empty, FALSE);
    gtk_box_append(GTK_BOX(box), d.empty);
    d.roots = g_list_store_new(MC2VR_TYPE_OUTLINE_ITEM);
    d.tree = gtk_tree_list_model_new(G_LIST_MODEL(d.roots), FALSE, TRUE, children_of, nullptr, nullptr);
    d.sel = gtk_single_selection_new(G_LIST_MODEL(d.tree));
    gtk_single_selection_set_autoselect(d.sel, FALSE);
    gtk_single_selection_set_can_unselect(d.sel, TRUE);
    g_signal_connect(d.sel, "notify::selected-item", G_CALLBACK(on_selected), self);
    GtkListItemFactory *f = gtk_signal_list_item_factory_new();
    g_signal_connect(f, "setup", G_CALLBACK(row_setup), nullptr);
    g_signal_connect(f, "bind", G_CALLBACK(row_bind), nullptr);
    g_signal_connect(f, "unbind", G_CALLBACK(row_unbind), nullptr);
    d.view = gtk_list_view_new(GTK_SELECTION_MODEL(d.sel), f);
    gtk_widget_add_css_class(d.view, "navigation-sidebar");
    g_signal_connect(d.view, "activate", G_CALLBACK(+[](GtkListView *, guint pos, Mc2vrOutline *self) {
        GtkTreeListRow *row = gtk_tree_list_model_get_row(self->d->tree, pos);
        if (!row)
            return;
        std::string key = mc2vr_outline_item_get_entry(row_item(row)).key;
        g_object_unref(row);
        g_signal_emit(self, activated_signal, 0, key.c_str());
    }), self);
    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), d.view);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand(scroll, TRUE);
    gtk_box_append(GTK_BOX(box), scroll);
    g::set_child(GTK_WIDGET(self), box);
}

static void mc2vr_outline_dispose(GObject *obj)
{
    g::clear_children(GTK_WIDGET(obj));
    G_OBJECT_CLASS(mc2vr_outline_parent_class)->dispose(obj);
}

static void mc2vr_outline_finalize(GObject *obj)
{
    delete MC2VR_OUTLINE(obj)->d;
    G_OBJECT_CLASS(mc2vr_outline_parent_class)->finalize(obj);
}

static void mc2vr_outline_set_property(GObject *obj, guint id, const GValue *value, GParamSpec *spec)
{
    auto *self = MC2VR_OUTLINE(obj);
    switch (id) {
    case PROP_SELECTED: mc2vr_outline_set_selected(self, g_value_get_string(value)); break;
    case PROP_FOLLOW_DOCUMENT: self->d->follow = g_value_get_boolean(value); break;
    default: G_OBJECT_WARN_INVALID_PROPERTY_ID(obj, id, spec);
    }
}

static void mc2vr_outline_get_property(GObject *obj, guint id, GValue *value, GParamSpec *spec)
{
    auto *self = MC2VR_OUTLINE(obj);
    switch (id) {
    case PROP_SELECTED: g_value_set_string(value, self->d->selected.c_str()); break;
    case PROP_FOLLOW_DOCUMENT: g_value_set_boolean(value, self->d->follow); break;
    default: G_OBJECT_WARN_INVALID_PROPERTY_ID(obj, id, spec);
    }
}

static void mc2vr_outline_class_init(Mc2vrOutlineClass *klass)
{
    GObjectClass *oc = G_OBJECT_CLASS(klass);
    oc->dispose = mc2vr_outline_dispose;
    oc->finalize = mc2vr_outline_finalize;
    oc->set_property = mc2vr_outline_set_property;
    oc->get_property = mc2vr_outline_get_property;
    props[PROP_SELECTED] = g_param_spec_string("selected", nullptr, "The selected entry's key (\"\" = none)", "",
                                               GParamFlags(G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY));
    props[PROP_FOLLOW_DOCUMENT] = g_param_spec_boolean(
        "follow-document", nullptr, "The selection is the document's selected node", FALSE,
        GParamFlags(G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS));
    g_object_class_install_properties(oc, N_PROPS, props);
    activated_signal = g_signal_new("activated", MC2VR_TYPE_OUTLINE, G_SIGNAL_RUN_LAST, 0, nullptr, nullptr, nullptr,
                                    G_TYPE_NONE, 1, G_TYPE_STRING);
    gtk_widget_class_set_layout_manager_type(GTK_WIDGET_CLASS(klass), GTK_TYPE_BIN_LAYOUT);
    gtk_widget_class_set_css_name(GTK_WIDGET_CLASS(klass), "mc2vr-outline");
}

// content: the entries; selection: the document's selected node (follow-document)
static void outline_refresh(Mc2vrComponent *component, Mc2vrChange change)
{
    auto *self = MC2VR_OUTLINE(component);
    OutlineImpl &d = *self->d;
    if (d.follow && (change & (MC2VR_CHANGE_CONTENT | MC2VR_CHANGE_SELECTION)) && d.selected != d.doc->selected_node()) {
        d.selected = d.doc->selected_node();
        g_object_notify_by_pspec(G_OBJECT(self), props[PROP_SELECTED]);
    }
    if (change & MC2VR_CHANGE_CONTENT)
        sync_outline(self);
    else if (change & MC2VR_CHANGE_SELECTION)
        apply_selection(self);
}

static void outline_component_init(Mc2vrComponentInterface *iface)
{
    iface->refresh = outline_refresh;
}

GtkWidget *mc2vr_outline_new(Document *doc, OutlineSource source, const char *filter_placeholder,
                             gboolean follow_document)
{
    auto *self = MC2VR_OUTLINE(g_object_new(MC2VR_TYPE_OUTLINE, "follow-document", follow_document, nullptr));
    OutlineImpl &d = *self->d;
    d.doc = doc;
    d.source = std::move(source);
    gtk_search_entry_set_placeholder_text(GTK_SEARCH_ENTRY(d.search), filter_placeholder);
    if (d.follow)
        d.selected = doc->selected_node();
    sync_outline(self);
    if (!d.follow && d.selected.empty() && !d.shown.empty())
        mc2vr_outline_set_selected(self, d.shown.front().key.c_str());   // something to inspect
    return GTK_WIDGET(self);
}

const char *mc2vr_outline_get_selected(Mc2vrOutline *self)
{
    return self->d->selected.c_str();
}

void mc2vr_outline_set_selected(Mc2vrOutline *self, const char *key)
{
    OutlineImpl &d = *self->d;
    std::string k = key ? key : "";
    if (k == d.selected)
        return;
    d.selected = k;
    g_object_notify_by_pspec(G_OBJECT(self), props[PROP_SELECTED]);
    if (d.follow && d.doc)
        d.doc->select_node(k);
    apply_selection(self);
}
