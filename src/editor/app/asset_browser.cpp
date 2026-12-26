#include "editor/app/asset_browser.hpp"

#include <string>
#include <vector>

#include "editor/app/browser_item.hpp"
#include "editor/app/gobject_util.hpp"

using namespace mc2vr::editor;
namespace g = mc2vr::editor::gobj;

namespace {

struct BrowserImpl {
    Browser *browser = nullptr;
    GListStore *roots = nullptr;             // the tree's top level: a folder item per root (owned by the tree model)
    GtkTreeListModel *tree = nullptr;        // owned by tree_sel
    GtkSingleSelection *tree_sel = nullptr;  // owned by the tree view
    GListStore *items = nullptr;             // the selected folder: subfolders, then its assets (owned by filtered)
    GtkCustomFilter *filter = nullptr;       // the search entry's (owned by filtered)
    GtkFilterListModel *filtered = nullptr;  // owned by list_sel
    GtkSingleSelection *list_sel = nullptr;  // owned by the list view
    GtkWidget *tree_view = nullptr, *list_view = nullptr, *search = nullptr, *header = nullptr;
    std::size_t root = 0;
    std::string folder;
};

enum { PROP_0, PROP_ROOT, PROP_FOLDER, N_PROPS };
GParamSpec *props[N_PROPS];
guint activated_signal;

}  // namespace

struct _Mc2vrAssetBrowser {
    GtkWidget parent_instance;
    BrowserImpl *d;
};

G_DEFINE_FINAL_TYPE(Mc2vrAssetBrowser, mc2vr_asset_browser, GTK_TYPE_WIDGET)

namespace {

Mc2vrBrowserItem *folder_item(Mc2vrAssetBrowser *self, std::size_t root, const FolderNode &n)
{
    return mc2vr_browser_item_new_folder(guint(root), n, self->d->browser->source(root).read_only());
}

// a tree row's folder item (a new reference)
Mc2vrBrowserItem *row_item(GtkTreeListRow *row)
{
    return MC2VR_BROWSER_ITEM(gtk_tree_list_row_get_item(row));
}

GListModel *children_of(gpointer item, gpointer user)
{
    auto *self = MC2VR_ASSET_BROWSER(user);
    auto *it = MC2VR_BROWSER_ITEM(item);
    std::size_t root = mc2vr_browser_item_get_root(it);
    const FolderNode *n = self->d->browser->folder(root, mc2vr_browser_item_get_path(it));
    if (!n || n->children.empty())
        return nullptr;
    GListStore *store = g_list_store_new(MC2VR_TYPE_BROWSER_ITEM);
    for (const FolderNode &c : n->children) {
        Mc2vrBrowserItem *ci = folder_item(self, root, c);
        g_list_store_append(store, ci);
        g_object_unref(ci);
    }
    return G_LIST_MODEL(store);
}

// the header: the folder and what the (filtered) list shows
void update_header(Mc2vrAssetBrowser *self)
{
    BrowserImpl &d = *self->d;
    std::size_t folders = 0, assets = 0;
    GListModel *m = G_LIST_MODEL(d.filtered);
    for (guint i = 0; i < g_list_model_get_n_items(m); i++) {
        auto *it = MC2VR_BROWSER_ITEM(g_list_model_get_item(m, i));
        (mc2vr_browser_item_is_folder(it) ? folders : assets)++;
        g_object_unref(it);
    }
    const FolderNode *n = d.browser->folder(d.root, d.folder);
    std::string text = d.folder.empty() ? (n ? n->name : std::string()) : d.folder;
    text += " — ";
    if (folders)
        text += std::to_string(folders) + (folders == 1 ? " folder, " : " folders, ");
    text += std::to_string(assets) + (assets == 1 ? " asset" : " assets");
    gtk_label_set_text(GTK_LABEL(d.header), text.c_str());
}

// the selected folder's subfolders and assets into the list (the filter applies on top)
void refill_list(Mc2vrAssetBrowser *self)
{
    BrowserImpl &d = *self->d;
    std::vector<gpointer> items;
    bool read_only = d.root < d.browser->root_count() && d.browser->source(d.root).read_only();
    if (const FolderNode *n = d.browser->folder(d.root, d.folder))
        for (const FolderNode &c : n->children)
            items.push_back(folder_item(self, d.root, c));
    for (const BrowserEntry &e : d.browser->list(d.root, d.folder))
        items.push_back(mc2vr_browser_item_new_asset(guint(d.root), e, read_only));
    g_list_store_splice(d.items, 0, g_list_model_get_n_items(G_LIST_MODEL(d.items)), items.data(), guint(items.size()));
    for (gpointer p : items)
        g_object_unref(p);
    update_header(self);
}

void set_folder(Mc2vrAssetBrowser *self, std::size_t root, const std::string &path)
{
    BrowserImpl &d = *self->d;
    if (root == d.root && path == d.folder)
        return;
    bool root_changed = root != d.root;
    d.root = root;
    d.folder = path;
    refill_list(self);
    if (root_changed)
        g_object_notify_by_pspec(G_OBJECT(self), props[PROP_ROOT]);
    g_object_notify_by_pspec(G_OBJECT(self), props[PROP_FOLDER]);
}

void on_folder_selected(GtkSingleSelection *sel, GParamSpec *, Mc2vrAssetBrowser *self)
{
    auto *row = static_cast<GtkTreeListRow *>(gtk_single_selection_get_selected_item(sel));
    if (!row)
        return;
    Mc2vrBrowserItem *item = row_item(row);
    set_folder(self, mc2vr_browser_item_get_root(item), mc2vr_browser_item_get_path(item));
    g_object_unref(item);
}

// tree rows: an expander, a folder icon, the name, the folder's own asset count
void tree_setup(GtkSignalListItemFactory *, GtkListItem *item, gpointer)
{
    GtkWidget *exp = gtk_tree_expander_new();
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_append(GTK_BOX(box), gtk_image_new_from_icon_name("folder-symbolic"));
    GtkWidget *name = g::label("");
    gtk_widget_set_hexpand(name, TRUE);
    gtk_box_append(GTK_BOX(box), name);
    gtk_box_append(GTK_BOX(box), g::label("", "dim"));
    gtk_tree_expander_set_child(GTK_TREE_EXPANDER(exp), box);
    gtk_list_item_set_child(item, exp);
}

void tree_bind(GtkSignalListItemFactory *, GtkListItem *item, gpointer user)
{
    auto *self = MC2VR_ASSET_BROWSER(user);
    auto *row = GTK_TREE_LIST_ROW(gtk_list_item_get_item(item));
    GtkWidget *exp = gtk_list_item_get_child(item);
    gtk_tree_expander_set_list_row(GTK_TREE_EXPANDER(exp), row);
    Mc2vrBrowserItem *it = row_item(row);
    const FolderNode *n = self->d->browser->folder(mc2vr_browser_item_get_root(it), mc2vr_browser_item_get_path(it));
    GtkWidget *box = gtk_tree_expander_get_child(GTK_TREE_EXPANDER(exp));
    GtkWidget *name = gtk_widget_get_next_sibling(gtk_widget_get_first_child(box));
    GtkWidget *count = gtk_widget_get_next_sibling(name);
    std::string label = mc2vr_browser_item_get_name(it);
    if (!*mc2vr_browser_item_get_path(it) && mc2vr_browser_item_get_read_only(it))
        label += " (read-only)";
    gtk_label_set_text(GTK_LABEL(name), label.c_str());
    gtk_label_set_text(GTK_LABEL(count), n && n->assets ? std::to_string(n->assets).c_str() : "");
    std::string tip = n ? std::to_string(n->assets) + " here, " + std::to_string(n->total) + " in total" : std::string();
    gtk_widget_set_tooltip_text(box, tip.c_str());
    g_object_unref(it);
}

// list rows: an icon, the name, the kind
void list_setup(GtkSignalListItemFactory *, GtkListItem *item, gpointer)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_margin_start(box, 6);
    gtk_widget_set_margin_end(box, 6);
    gtk_box_append(GTK_BOX(box), gtk_image_new());
    GtkWidget *name = g::label("");
    gtk_label_set_ellipsize(GTK_LABEL(name), PANGO_ELLIPSIZE_END);
    gtk_widget_set_hexpand(name, TRUE);
    gtk_box_append(GTK_BOX(box), name);
    gtk_box_append(GTK_BOX(box), g::label("", "kind", 1));
    gtk_list_item_set_child(item, box);
}

void list_bind(GtkSignalListItemFactory *, GtkListItem *item, gpointer)
{
    auto *it = MC2VR_BROWSER_ITEM(gtk_list_item_get_item(item));
    GtkWidget *box = gtk_list_item_get_child(item);
    GtkWidget *icon = gtk_widget_get_first_child(box);
    GtkWidget *name = gtk_widget_get_next_sibling(icon);
    GtkWidget *kind = gtk_widget_get_next_sibling(name);
    bool folder = mc2vr_browser_item_is_folder(it);
    gtk_image_set_from_icon_name(GTK_IMAGE(icon), mc2vr_browser_item_get_icon_name(it));
    gtk_label_set_text(GTK_LABEL(name), mc2vr_browser_item_get_name(it));
    gtk_label_set_text(GTK_LABEL(kind), folder ? "folder" : mc2vr_browser_item_get_asset_kind(it));
    std::string tip = folder ? std::string(mc2vr_browser_item_get_path(it)) + "\ndouble-click: open the folder"
                             : std::string(mc2vr_browser_item_get_id(it)) +
                                   (mc2vr_browser_item_get_read_only(it) ? "\nread-only" : "\ndouble-click: open");
    gtk_widget_set_tooltip_text(box, tip.c_str());
}

gboolean filter_match(gpointer item, gpointer user)
{
    auto *self = MC2VR_ASSET_BROWSER(user);
    return Browser::matches(mc2vr_browser_item_get_name(MC2VR_BROWSER_ITEM(item)),
                            gtk_editable_get_text(GTK_EDITABLE(self->d->search)));
}

bool select_folder(Mc2vrAssetBrowser *self, std::size_t root, const std::string &folder);

void on_list_activate(GtkListView *, guint pos, Mc2vrAssetBrowser *self)
{
    BrowserImpl &d = *self->d;
    auto *it = static_cast<Mc2vrBrowserItem *>(g_list_model_get_item(G_LIST_MODEL(d.filtered), pos));
    if (!it)
        return;
    if (mc2vr_browser_item_is_folder(it)) {
        gtk_editable_set_text(GTK_EDITABLE(d.search), "");
        select_folder(self, mc2vr_browser_item_get_root(it), mc2vr_browser_item_get_path(it));
    } else {
        g_signal_emit(self, activated_signal, 0, mc2vr_browser_item_get_root(it), mc2vr_browser_item_get_id(it));
    }
    g_object_unref(it);
}

GtkWidget *scrolled(GtkWidget *child)
{
    GtkWidget *s = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(s), child);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(s), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand(s, TRUE);
    return s;
}

void fill_roots(Mc2vrAssetBrowser *self)
{
    BrowserImpl &d = *self->d;
    std::vector<gpointer> items;
    for (std::size_t r = 0; r < d.browser->root_count(); r++)
        items.push_back(folder_item(self, r, d.browser->tree(r)));
    g_list_store_splice(d.roots, 0, g_list_model_get_n_items(G_LIST_MODEL(d.roots)), items.data(), guint(items.size()));
    for (gpointer p : items)
        g_object_unref(p);
    // roots start expanded
    for (guint i = 0; i < g_list_model_get_n_items(G_LIST_MODEL(d.tree)); i++) {
        GtkTreeListRow *row = gtk_tree_list_model_get_row(d.tree, i);
        if (row && gtk_tree_list_row_get_depth(row) == 0)
            gtk_tree_list_row_set_expanded(row, TRUE);
        if (row)
            g_object_unref(row);
    }
}

// Selects the tree row of (root, folder), expanding its ancestors; false if not found.
bool select_folder(Mc2vrAssetBrowser *self, std::size_t root, const std::string &folder)
{
    BrowserImpl &d = *self->d;
    // n_items grows as ancestors expand (their children are inserted after them)
    for (guint i = 0; i < g_list_model_get_n_items(G_LIST_MODEL(d.tree)); i++) {
        GtkTreeListRow *row = gtk_tree_list_model_get_row(d.tree, i);
        if (!row)
            continue;
        Mc2vrBrowserItem *it = row_item(row);
        std::string path = mc2vr_browser_item_get_path(it);
        bool same_root = mc2vr_browser_item_get_root(it) == root;
        g_object_unref(it);
        if (same_root) {
            if (path == folder) {
                g_object_unref(row);
                gtk_single_selection_set_selected(d.tree_sel, i);
                set_folder(self, root, folder);   // also when the row was selected already
                return true;
            }
            if (path.empty() || folder.rfind(path + "/", 0) == 0)
                gtk_tree_list_row_set_expanded(row, TRUE);
        }
        g_object_unref(row);
    }
    return false;
}

}  // namespace

static void mc2vr_asset_browser_init(Mc2vrAssetBrowser *self)
{
    self->d = new BrowserImpl;
    BrowserImpl &d = *self->d;

    d.roots = g_list_store_new(MC2VR_TYPE_BROWSER_ITEM);
    d.tree = gtk_tree_list_model_new(G_LIST_MODEL(d.roots), FALSE, FALSE, children_of, self, nullptr);
    d.tree_sel = gtk_single_selection_new(G_LIST_MODEL(d.tree));
    g_signal_connect(d.tree_sel, "notify::selected-item", G_CALLBACK(on_folder_selected), self);
    GtkListItemFactory *tf = gtk_signal_list_item_factory_new();
    g_signal_connect(tf, "setup", G_CALLBACK(tree_setup), self);
    g_signal_connect(tf, "bind", G_CALLBACK(tree_bind), self);
    d.tree_view = gtk_list_view_new(GTK_SELECTION_MODEL(d.tree_sel), tf);
    gtk_widget_add_css_class(d.tree_view, "navigation-sidebar");

    d.items = g_list_store_new(MC2VR_TYPE_BROWSER_ITEM);
    d.filter = gtk_custom_filter_new(filter_match, self, nullptr);
    d.filtered = gtk_filter_list_model_new(G_LIST_MODEL(d.items), GTK_FILTER(d.filter));
    g_signal_connect_swapped(d.filtered, "items-changed", G_CALLBACK(update_header), self);
    d.list_sel = gtk_single_selection_new(G_LIST_MODEL(d.filtered));
    gtk_single_selection_set_autoselect(d.list_sel, FALSE);
    gtk_single_selection_set_can_unselect(d.list_sel, TRUE);
    GtkListItemFactory *lf = gtk_signal_list_item_factory_new();
    g_signal_connect(lf, "setup", G_CALLBACK(list_setup), self);
    g_signal_connect(lf, "bind", G_CALLBACK(list_bind), self);
    d.list_view = gtk_list_view_new(GTK_SELECTION_MODEL(d.list_sel), lf);
    g_signal_connect(d.list_view, "activate", G_CALLBACK(on_list_activate), self);

    d.search = gtk_search_entry_new();
    gtk_search_entry_set_placeholder_text(GTK_SEARCH_ENTRY(d.search), "Filter by name");
    g_signal_connect(d.search, "search-changed", G_CALLBACK(+[](GtkSearchEntry *, gpointer p) {
        gtk_filter_changed(GTK_FILTER(MC2VR_ASSET_BROWSER(p)->d->filter), GTK_FILTER_CHANGE_DIFFERENT);
    }), self);
    d.header = g::label("", "heading");
    gtk_label_set_ellipsize(GTK_LABEL(d.header), PANGO_ELLIPSIZE_START);

    GtkWidget *top = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    GtkWidget *top_title = g::label("Folders", "dim");
    gtk_widget_set_margin_start(top_title, 8);
    gtk_widget_set_margin_top(top_title, 4);
    gtk_box_append(GTK_BOX(top), top_title);
    gtk_box_append(GTK_BOX(top), scrolled(d.tree_view));
    GtkWidget *bottom = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_set_margin_start(bottom, 4);
    gtk_widget_set_margin_end(bottom, 4);
    gtk_widget_set_margin_top(bottom, 4);
    gtk_box_append(GTK_BOX(bottom), d.header);
    gtk_box_append(GTK_BOX(bottom), d.search);
    gtk_box_append(GTK_BOX(bottom), scrolled(d.list_view));
    GtkWidget *paned = gtk_paned_new(GTK_ORIENTATION_VERTICAL);
    gtk_paned_set_start_child(GTK_PANED(paned), top);
    gtk_paned_set_end_child(GTK_PANED(paned), bottom);
    gtk_paned_set_position(GTK_PANED(paned), 260);
    g::set_child(GTK_WIDGET(self), paned);
}

static void mc2vr_asset_browser_dispose(GObject *obj)
{
    g::clear_children(GTK_WIDGET(obj));
    G_OBJECT_CLASS(mc2vr_asset_browser_parent_class)->dispose(obj);
}

static void mc2vr_asset_browser_finalize(GObject *obj)
{
    delete MC2VR_ASSET_BROWSER(obj)->d;
    G_OBJECT_CLASS(mc2vr_asset_browser_parent_class)->finalize(obj);
}

static void mc2vr_asset_browser_get_property(GObject *obj, guint id, GValue *value, GParamSpec *spec)
{
    BrowserImpl &d = *MC2VR_ASSET_BROWSER(obj)->d;
    switch (id) {
    case PROP_ROOT: g_value_set_uint(value, guint(d.root)); break;
    case PROP_FOLDER: g_value_set_string(value, d.folder.c_str()); break;
    default: G_OBJECT_WARN_INVALID_PROPERTY_ID(obj, id, spec);
    }
}

static void mc2vr_asset_browser_class_init(Mc2vrAssetBrowserClass *klass)
{
    GObjectClass *oc = G_OBJECT_CLASS(klass);
    oc->dispose = mc2vr_asset_browser_dispose;
    oc->finalize = mc2vr_asset_browser_finalize;
    oc->get_property = mc2vr_asset_browser_get_property;
    auto ro = GParamFlags(G_PARAM_READABLE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);
    props[PROP_ROOT] = g_param_spec_uint("root", nullptr, "The selected folder's root", 0, G_MAXUINT, 0, ro);
    props[PROP_FOLDER] = g_param_spec_string("folder", nullptr, "The selected folder (\"\" = the root)", "", ro);
    g_object_class_install_properties(oc, N_PROPS, props);
    activated_signal = g_signal_new("asset-activated", MC2VR_TYPE_ASSET_BROWSER, G_SIGNAL_RUN_LAST, 0, nullptr,
                                    nullptr, nullptr, G_TYPE_NONE, 2, G_TYPE_UINT, G_TYPE_STRING);
    gtk_widget_class_set_layout_manager_type(GTK_WIDGET_CLASS(klass), GTK_TYPE_BIN_LAYOUT);
    gtk_widget_class_set_css_name(GTK_WIDGET_CLASS(klass), "mc2vr-asset-browser");
}

GtkWidget *mc2vr_asset_browser_new(Browser *browser)
{
    auto *self = MC2VR_ASSET_BROWSER(g_object_new(MC2VR_TYPE_ASSET_BROWSER, nullptr));
    self->d->browser = browser;
    fill_roots(self);
    refill_list(self);
    return GTK_WIDGET(self);
}

void mc2vr_asset_browser_reload(Mc2vrAssetBrowser *self)
{
    BrowserImpl &d = *self->d;
    std::size_t root = d.root;
    std::string folder = d.folder;
    d.browser->refresh();
    fill_roots(self);
    if (!select_folder(self, root, folder))
        select_folder(self, 0, "");
    refill_list(self);   // the same folder's new contents
}

void mc2vr_asset_browser_reveal(Mc2vrAssetBrowser *self, guint root, const char *id)
{
    BrowserImpl &d = *self->d;
    const BrowserEntry *e = d.browser->find(root, id);
    if (!e)
        return;
    gtk_editable_set_text(GTK_EDITABLE(d.search), "");
    gtk_filter_changed(GTK_FILTER(d.filter), GTK_FILTER_CHANGE_LESS_STRICT);
    if (!select_folder(self, root, e->folder))
        return;
    GListModel *m = G_LIST_MODEL(d.filtered);
    for (guint i = 0; i < g_list_model_get_n_items(m); i++) {
        auto *it = MC2VR_BROWSER_ITEM(g_list_model_get_item(m, i));
        bool hit = !mc2vr_browser_item_is_folder(it) && std::string(mc2vr_browser_item_get_id(it)) == id;
        g_object_unref(it);
        if (hit) {
            gtk_single_selection_set_selected(d.list_sel, i);
#if GTK_CHECK_VERSION(4, 12, 0)
            gtk_list_view_scroll_to(GTK_LIST_VIEW(d.list_view), i, GTK_LIST_SCROLL_NONE, nullptr);
#endif
            break;
        }
    }
}
