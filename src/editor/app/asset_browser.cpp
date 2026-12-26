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
    GListStore *items = nullptr;             // the listing: subfolders, then assets (owned by list_sel / sections)
    GtkSortListModel *sections = nullptr;    // items in sections by location (a global search's; owned here)
    GtkListItemFactory *header_factory = nullptr;   // the sections' headers (owned here)
    GtkSingleSelection *list_sel = nullptr;  // owned by the list view
    GtkWidget *tree_view = nullptr, *list_view = nullptr, *search = nullptr, *scope = nullptr, *header = nullptr;
    GtkWidget *menu = nullptr;               // the context menu (a GtkPopoverMenu child of the widget)
    std::size_t root = 0;
    std::string folder;
    std::string listed_filter;   // the search text the list was filled for
    bool global = false;         // the search scope: every root and folder (else the shown folder's list)
    bool listed_global = false;  // the list holds global search hits
    bool keep_search = false;    // a reload re-selecting the folder: not the user opening one
    // the context menu's target: a folder (id "") or an asset (id, its folder)
    std::size_t ctx_root = 0;
    std::string ctx_folder, ctx_id;
};

enum { PROP_0, PROP_ROOT, PROP_FOLDER, N_PROPS };
GParamSpec *props[N_PROPS];
// the search scope chosen last (kept for the session)
bool global_search = false;
guint activated_signal, new_asset_signal, override_signal, message_signal;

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

// the header: the folder and what the list shows
void update_header(Mc2vrAssetBrowser *self)
{
    BrowserImpl &d = *self->d;
    std::size_t folders = 0, assets = 0;
    GListModel *m = G_LIST_MODEL(d.items);
    for (guint i = 0; i < g_list_model_get_n_items(m); i++) {
        auto *it = MC2VR_BROWSER_ITEM(g_list_model_get_item(m, i));
        (mc2vr_browser_item_is_folder(it) ? folders : assets)++;
        g_object_unref(it);
    }
    const FolderNode *n = d.browser->folder(d.root, d.folder);
    std::string text = d.listed_global ? std::string("everywhere") : d.folder.empty() ? (n ? n->name : std::string()) : d.folder;
    text += " — ";
    if (!d.listed_filter.empty())
        text += "found ";
    if (folders)
        text += std::to_string(folders) + (folders == 1 ? " folder, " : " folders, ");
    text += std::to_string(assets) + (assets == 1 ? " asset" : " assets");
    gtk_label_set_text(GTK_LABEL(d.header), text.c_str());
}

// The list: the selected folder's subfolders and assets, filtered by the search text (local
// scope); a global search with a text: the matching folders and assets of every root.
void refill_list(Mc2vrAssetBrowser *self)
{
    BrowserImpl &d = *self->d;
    std::vector<gpointer> items;
    std::string filter = gtk_editable_get_text(GTK_EDITABLE(d.search));
    d.listed_filter = filter;
    d.listed_global = d.global && !filter.empty();
    if (d.listed_global) {
        for (std::size_t r = 0; r < d.browser->root_count(); r++)
            for (const FolderNode *f : d.browser->folders(r, {}, filter, Browser::Scope::Root))
                items.push_back(folder_item(self, r, *f));
        for (std::size_t r = 0; r < d.browser->root_count(); r++)
            for (const BrowserEntry &e : d.browser->list(r, {}, filter, Browser::Scope::Root))
                items.push_back(mc2vr_browser_item_new_asset(guint(r), e, d.browser->source(r).read_only()));
    } else {
        bool read_only = d.root < d.browser->root_count() && d.browser->source(d.root).read_only();
        for (const FolderNode *f : d.browser->folders(d.root, d.folder, filter))
            items.push_back(folder_item(self, d.root, *f));
        for (const BrowserEntry &e : d.browser->list(d.root, d.folder, filter))
            items.push_back(mc2vr_browser_item_new_asset(guint(d.root), e, read_only));
    }
    g_list_store_splice(d.items, 0, g_list_model_get_n_items(G_LIST_MODEL(d.items)), items.data(), guint(items.size()));
    for (gpointer p : items)
        g_object_unref(p);
    // a global search's hits in sections by where they are (the header names it), else the plain list
    GListModel *shown = d.listed_global ? G_LIST_MODEL(d.sections) : G_LIST_MODEL(d.items);
    if (gtk_single_selection_get_model(d.list_sel) != shown) {
        gtk_list_view_set_header_factory(GTK_LIST_VIEW(d.list_view), d.listed_global ? d.header_factory : nullptr);
        gtk_single_selection_set_model(d.list_sel, shown);
    }
    update_header(self);
}

// A search hit's section: its root and folder (a folder's: its parent), "<root>/<folder>".
std::string location_of(BrowserImpl &d, Mc2vrBrowserItem *it)
{
    std::size_t r = mc2vr_browser_item_get_root(it);
    std::string where = mc2vr_browser_item_get_path(it);
    if (mc2vr_browser_item_is_folder(it))
        where = where.rfind('/') == std::string::npos ? std::string() : where.substr(0, where.rfind('/'));
    std::string root = r < d.browser->root_count() ? d.browser->source(r).label() : std::string();
    return root + (where.empty() ? "" : "/" + where);
}

// sections in root order, then by location
int compare_location(gconstpointer a, gconstpointer b, gpointer user)
{
    BrowserImpl &d = *static_cast<BrowserImpl *>(user);
    auto *ia = MC2VR_BROWSER_ITEM(const_cast<gpointer>(a)), *ib = MC2VR_BROWSER_ITEM(const_cast<gpointer>(b));
    guint ra = mc2vr_browser_item_get_root(ia), rb = mc2vr_browser_item_get_root(ib);
    if (ra != rb)
        return ra < rb ? -1 : 1;
    int c = location_of(d, ia).compare(location_of(d, ib));
    return c < 0 ? -1 : c > 0 ? 1 : 0;
}

void header_setup(GtkSignalListItemFactory *, GtkListHeader *header, gpointer)
{
    GtkWidget *l = g::label("", "heading");
    gtk_label_set_ellipsize(GTK_LABEL(l), PANGO_ELLIPSIZE_START);
    gtk_widget_set_margin_start(l, 6);
    gtk_widget_set_margin_top(l, 6);
    gtk_list_header_set_child(header, l);
}

void header_bind(GtkSignalListItemFactory *, GtkListHeader *header, gpointer user)
{
    auto *it = MC2VR_BROWSER_ITEM(gtk_list_header_get_item(header));
    gtk_label_set_text(GTK_LABEL(gtk_list_header_get_child(header)),
                       it ? location_of(*MC2VR_ASSET_BROWSER(user)->d, it).c_str() : "");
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
    // opening a folder shows its own listing: the search goes
    BrowserImpl &d = *self->d;
    bool cleared = !d.keep_search && *gtk_editable_get_text(GTK_EDITABLE(d.search));
    if (cleared)
        gtk_editable_set_text(GTK_EDITABLE(d.search), "");
    std::size_t root = mc2vr_browser_item_get_root(item);
    std::string path = mc2vr_browser_item_get_path(item);
    if (cleared && root == d.root && path == d.folder)
        refill_list(self);   // the same folder: set_folder wouldn't refill
    set_folder(self, root, path);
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
    g_object_set_data(G_OBJECT(exp), "list-item", item);   // a right-click finds its row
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
    // the name has the room: the kind label shrinks first (ellipsized, a small natural width)
    GtkWidget *kind = g::label("", "kind", 1);
    gtk_label_set_ellipsize(GTK_LABEL(kind), PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(GTK_LABEL(kind), 18);
    gtk_box_append(GTK_BOX(box), kind);
    gtk_list_item_set_child(item, box);
    g_object_set_data(G_OBJECT(box), "list-item", item);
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
    // its kind; a stock asset we override: so (a global search's location is the section header)
    std::string k = folder ? "folder" : mc2vr_browser_item_get_asset_kind(it);
    std::string where = mc2vr_browser_item_get_path(it), over = mc2vr_browser_item_get_override_file(it);
    if (!over.empty())
        k += " · overridden";
    gtk_label_set_text(GTK_LABEL(kind), k.c_str());
    std::string tip = folder ? where + "\ndouble-click: open the folder"
                             : std::string(mc2vr_browser_item_get_id(it)) +
                                   (mc2vr_browser_item_get_read_only(it) ? "\nread-only; double-click: view" : "\ndouble-click: open") +
                                   (over.empty() ? std::string() : "\noverridden by " + over);
    gtk_widget_set_tooltip_text(box, tip.c_str());
}

bool select_folder(Mc2vrAssetBrowser *self, std::size_t root, const std::string &folder);

// ---- context menu ------------------------------------------------------------------------------

// The browser item of the row under (x, y) of a list / tree view (a new reference), or null.
Mc2vrBrowserItem *item_at(GtkWidget *view, double x, double y)
{
    for (GtkWidget *w = gtk_widget_pick(view, x, y, GTK_PICK_DEFAULT); w && w != view; w = gtk_widget_get_parent(w)) {
        auto *li = static_cast<GtkListItem *>(g_object_get_data(G_OBJECT(w), "list-item"));
        if (!li)
            continue;
        gpointer it = gtk_list_item_get_item(li);
        if (GTK_IS_TREE_LIST_ROW(it))
            return row_item(GTK_TREE_LIST_ROW(it));
        return it ? MC2VR_BROWSER_ITEM(g_object_ref(it)) : nullptr;
    }
    return nullptr;
}

// Right-click: the menu for the row under the pointer, else for the shown folder.
void on_context_click(GtkGestureClick *gesture, int, double x, double y, Mc2vrAssetBrowser *self)
{
    BrowserImpl &d = *self->d;
    GtkWidget *view = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));
    d.ctx_root = d.root;
    d.ctx_folder = d.folder;
    d.ctx_id.clear();
    std::string over;
    if (Mc2vrBrowserItem *it = item_at(view, x, y)) {
        d.ctx_root = mc2vr_browser_item_get_root(it);
        d.ctx_folder = mc2vr_browser_item_get_path(it);
        if (!mc2vr_browser_item_is_folder(it))
            d.ctx_id = mc2vr_browser_item_get_id(it);
        over = mc2vr_browser_item_get_override_file(it);
        g_object_unref(it);
    }
    if (d.ctx_root >= d.browser->root_count())
        return;
    const BrowserSource &src = d.browser->source(d.ctx_root);
    bool stock_asset = src.read_only() && !d.ctx_id.empty();
    gtk_widget_action_set_enabled(GTK_WIDGET(self), "browser.new-asset", !src.read_only());
    gtk_widget_action_set_enabled(GTK_WIDGET(self), "browser.create-override", stock_asset && over.empty());
    gtk_widget_action_set_enabled(GTK_WIDGET(self), "browser.open-override", stock_asset && !over.empty());
    gtk_widget_action_set_enabled(GTK_WIDGET(self), "browser.open-in-file-browser",
                                  !src.disk_path(d.ctx_id.empty() ? d.ctx_folder : d.ctx_id).empty());
    graphene_point_t at = GRAPHENE_POINT_INIT(float(x), float(y)), p;
    if (!gtk_widget_compute_point(view, GTK_WIDGET(self), &at, &p))
        return;
    GdkRectangle r = {int(p.x), int(p.y), 1, 1};
    gtk_popover_set_pointing_to(GTK_POPOVER(d.menu), &r);
    gtk_popover_popup(GTK_POPOVER(d.menu));
    gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
}

void add_context_menu(Mc2vrAssetBrowser *self, GtkWidget *view)
{
    GtkGesture *click = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(click), GDK_BUTTON_SECONDARY);
    g_signal_connect(click, "pressed", G_CALLBACK(on_context_click), self);
    gtk_widget_add_controller(view, GTK_EVENT_CONTROLLER(click));
}

void action_new_asset(GtkWidget *widget, const char *, GVariant *)
{
    auto *self = MC2VR_ASSET_BROWSER(widget);
    g_signal_emit(self, new_asset_signal, 0, guint(self->d->ctx_root), self->d->ctx_folder.c_str());
}

// a read-only asset's override (both actions: the window creates it if there is none, then opens it)
void action_override(GtkWidget *widget, const char *, GVariant *)
{
    auto *self = MC2VR_ASSET_BROWSER(widget);
    g_signal_emit(self, override_signal, 0, guint(self->d->ctx_root), self->d->ctx_id.c_str());
}

void on_launched(GObject *src, GAsyncResult *res, gpointer p)
{
    auto *self = MC2VR_ASSET_BROWSER(p);
    GError *err = nullptr;
    gboolean ok = g_object_get_data(src, "containing")
                      ? gtk_file_launcher_open_containing_folder_finish(GTK_FILE_LAUNCHER(src), res, &err)
                      : gtk_file_launcher_launch_finish(GTK_FILE_LAUNCHER(src), res, &err);
    if (!ok && err && !g_error_matches(err, GTK_DIALOG_ERROR, GTK_DIALOG_ERROR_DISMISSED))
        g_signal_emit(self, message_signal, 0, (std::string("can't open the file browser: ") + err->message).c_str());
    g_clear_error(&err);
    g_object_unref(self);
}

// an asset: its folder with the file selected (where the file manager supports it); a folder: itself
void action_open_in_file_browser(GtkWidget *widget, const char *, GVariant *)
{
    auto *self = MC2VR_ASSET_BROWSER(widget);
    BrowserImpl &d = *self->d;
    bool asset = !d.ctx_id.empty();
    std::filesystem::path path = d.browser->source(d.ctx_root).disk_path(asset ? d.ctx_id : d.ctx_folder);
    if (path.empty())
        return;
    GFile *file = g_file_new_for_path(path.string().c_str());
    GtkFileLauncher *l = gtk_file_launcher_new(file);
    auto *win = GTK_WINDOW(gtk_widget_get_root(widget));
    if (asset) {
        g_object_set_data(G_OBJECT(l), "containing", GINT_TO_POINTER(1));
        gtk_file_launcher_open_containing_folder(l, win, nullptr, on_launched, g_object_ref(self));
    } else {
        gtk_file_launcher_launch(l, win, nullptr, on_launched, g_object_ref(self));
    }
    g_object_unref(l);
    g_object_unref(file);
}

void on_list_activate(GtkListView *, guint pos, Mc2vrAssetBrowser *self)
{
    BrowserImpl &d = *self->d;
    auto *it = static_cast<Mc2vrBrowserItem *>(g_list_model_get_item(G_LIST_MODEL(d.list_sel), pos));
    if (!it)
        return;
    if (mc2vr_browser_item_is_folder(it)) {
        gtk_editable_set_text(GTK_EDITABLE(d.search), "");
        select_folder(self, mc2vr_browser_item_get_root(it), mc2vr_browser_item_get_path(it));
        if (!d.listed_filter.empty())
            refill_list(self);   // the folder was shown already: its own listing now
    } else {
        g_signal_emit(self, activated_signal, 0, mc2vr_browser_item_get_root(it), mc2vr_browser_item_get_id(it));
    }
    g_object_unref(it);
}

// the scope button's icon and tooltip, the search entry's placeholder
void show_scope(Mc2vrAssetBrowser *self)
{
    BrowserImpl &d = *self->d;
    gtk_button_set_icon_name(GTK_BUTTON(d.scope), d.global ? "folder-saved-search-symbolic" : "folder-open-symbolic");
    gtk_widget_set_tooltip_text(d.scope, d.global ? "Searching everywhere: every root and folder (click: this folder only)"
                                                  : "Filtering this folder's list (click: search everywhere)");
    gtk_search_entry_set_placeholder_text(GTK_SEARCH_ENTRY(d.search), d.global ? "Search everywhere" : "Filter this folder");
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
    // double-click / Enter on a folder: expand or collapse it (a click selects it for the list)
    g_signal_connect(d.tree_view, "activate", G_CALLBACK(+[](GtkListView *, guint pos, gpointer p) {
        auto *self = MC2VR_ASSET_BROWSER(p);
        if (GtkTreeListRow *row = gtk_tree_list_model_get_row(self->d->tree, pos)) {
            if (gtk_tree_list_row_is_expandable(row))
                gtk_tree_list_row_set_expanded(row, !gtk_tree_list_row_get_expanded(row));
            g_object_unref(row);
        }
    }), self);

    d.items = g_list_store_new(MC2VR_TYPE_BROWSER_ITEM);
    d.sections = gtk_sort_list_model_new(G_LIST_MODEL(g_object_ref(d.items)), nullptr);
    GtkCustomSorter *by_location = gtk_custom_sorter_new(compare_location, &d, nullptr);
    gtk_sort_list_model_set_section_sorter(d.sections, GTK_SORTER(by_location));
    g_object_unref(by_location);
    d.header_factory = gtk_signal_list_item_factory_new();
    g_signal_connect(d.header_factory, "setup", G_CALLBACK(header_setup), self);
    g_signal_connect(d.header_factory, "bind", G_CALLBACK(header_bind), self);
    d.list_sel = gtk_single_selection_new(G_LIST_MODEL(d.items));
    gtk_single_selection_set_autoselect(d.list_sel, FALSE);
    gtk_single_selection_set_can_unselect(d.list_sel, TRUE);
    GtkListItemFactory *lf = gtk_signal_list_item_factory_new();
    g_signal_connect(lf, "setup", G_CALLBACK(list_setup), self);
    g_signal_connect(lf, "bind", G_CALLBACK(list_bind), self);
    d.list_view = gtk_list_view_new(GTK_SELECTION_MODEL(d.list_sel), lf);
    g_signal_connect(d.list_view, "activate", G_CALLBACK(on_list_activate), self);

    d.search = gtk_search_entry_new();
    gtk_widget_set_hexpand(d.search, TRUE);
    d.global = global_search;
    d.scope = gtk_toggle_button_new();
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(d.scope), d.global);
    show_scope(self);
    g_signal_connect(d.scope, "toggled", G_CALLBACK(+[](GtkToggleButton *b, gpointer p) {
        auto *self = MC2VR_ASSET_BROWSER(p);
        self->d->global = global_search = gtk_toggle_button_get_active(b);
        show_scope(self);
        refill_list(self);
    }), self);
    g_signal_connect(d.search, "search-changed", G_CALLBACK(+[](GtkSearchEntry *e, gpointer p) {
        auto *self = MC2VR_ASSET_BROWSER(p);
        if (self->d->listed_filter != gtk_editable_get_text(GTK_EDITABLE(e)))   // not listed already (reveal)
            refill_list(self);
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
    GtkWidget *search_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_box_append(GTK_BOX(search_row), d.search);
    gtk_box_append(GTK_BOX(search_row), d.scope);
    gtk_box_append(GTK_BOX(bottom), search_row);
    gtk_box_append(GTK_BOX(bottom), scrolled(d.list_view));
    GtkWidget *paned = gtk_paned_new(GTK_ORIENTATION_VERTICAL);
    gtk_paned_set_start_child(GTK_PANED(paned), top);
    gtk_paned_set_end_child(GTK_PANED(paned), bottom);
    gtk_paned_set_position(GTK_PANED(paned), 400);   // the tree ~45 % of the default window's sidebar
    g::set_child(GTK_WIDGET(self), paned);

    add_context_menu(self, d.tree_view);
    add_context_menu(self, d.list_view);
    GMenu *menu = g_menu_new();
    g_menu_append(menu, "New asset here…", "browser.new-asset");
    g_menu_append(menu, "Open in file browser", "browser.open-in-file-browser");
    // a stock asset's: one of the two (the other hidden)
    for (auto [label, action] : {std::pair{"Create override", "browser.create-override"},
                                 std::pair{"Open override", "browser.open-override"}}) {
        GMenuItem *mi = g_menu_item_new(label, action);
        g_menu_item_set_attribute(mi, "hidden-when", "s", "action-disabled");
        g_menu_append_item(menu, mi);
        g_object_unref(mi);
    }
    d.menu = gtk_popover_menu_new_from_model(G_MENU_MODEL(menu));
    g_object_unref(menu);
    gtk_popover_set_has_arrow(GTK_POPOVER(d.menu), FALSE);
    gtk_widget_set_halign(d.menu, GTK_ALIGN_START);
    gtk_widget_set_parent(d.menu, GTK_WIDGET(self));
}

// the popover (a native child the layout manager skips) is placed here
static void mc2vr_asset_browser_size_allocate(GtkWidget *widget, int width, int height, int baseline)
{
    GTK_WIDGET_CLASS(mc2vr_asset_browser_parent_class)->size_allocate(widget, width, height, baseline);
    if (GtkWidget *menu = MC2VR_ASSET_BROWSER(widget)->d->menu)
        gtk_popover_present(GTK_POPOVER(menu));
}

static void mc2vr_asset_browser_dispose(GObject *obj)
{
    BrowserImpl &d = *MC2VR_ASSET_BROWSER(obj)->d;
    d.menu = nullptr;   // unparented with the other children
    g::clear_children(GTK_WIDGET(obj));
    g_clear_object(&d.sections);
    g_clear_object(&d.header_factory);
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
    new_asset_signal = g_signal_new("new-asset", MC2VR_TYPE_ASSET_BROWSER, G_SIGNAL_RUN_LAST, 0, nullptr, nullptr,
                                    nullptr, G_TYPE_NONE, 2, G_TYPE_UINT, G_TYPE_STRING);
    override_signal = g_signal_new("override", MC2VR_TYPE_ASSET_BROWSER, G_SIGNAL_RUN_LAST, 0, nullptr, nullptr,
                                   nullptr, G_TYPE_NONE, 2, G_TYPE_UINT, G_TYPE_STRING);
    message_signal = g::add_message_signal(MC2VR_TYPE_ASSET_BROWSER);
    GtkWidgetClass *wc = GTK_WIDGET_CLASS(klass);
    wc->size_allocate = mc2vr_asset_browser_size_allocate;
    gtk_widget_class_install_action(wc, "browser.new-asset", nullptr, action_new_asset);
    gtk_widget_class_install_action(wc, "browser.open-in-file-browser", nullptr, action_open_in_file_browser);
    gtk_widget_class_install_action(wc, "browser.create-override", nullptr, action_override);
    gtk_widget_class_install_action(wc, "browser.open-override", nullptr, action_override);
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
    if (!d.browser->refresh())
        return;   // nothing new: the selection stays
    d.keep_search = true;
    fill_roots(self);
    if (!select_folder(self, root, folder))
        select_folder(self, 0, "");
    d.keep_search = false;
    refill_list(self);   // the same folder's new contents
}

void mc2vr_asset_browser_reveal(Mc2vrAssetBrowser *self, guint root, const char *id)
{
    BrowserImpl &d = *self->d;
    const BrowserEntry *e = d.browser->find(root, id);
    if (!e)
        return;
    gtk_editable_set_text(GTK_EDITABLE(d.search), "");
    refill_list(self);
    if (!select_folder(self, root, e->folder))
        return;
    GListModel *m = G_LIST_MODEL(d.items);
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
