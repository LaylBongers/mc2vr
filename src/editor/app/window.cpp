#include "editor/app/window.hpp"

#include <epoxy/gl.h>

#include <algorithm>
#include <map>
#include <vector>

#include "editor/app/asset_browser.hpp"
#include "editor/app/asset_editor.hpp"
#include "editor/app/editors.hpp"
#include "editor/app/gobject_util.hpp"
#include "editor/app/modal.hpp"
#include "editor/app/new_asset_dialog.hpp"
#include "editor/app/viewport.hpp"
#include "editor/model/browser.hpp"

namespace mc2vr::editor {

namespace {

namespace g = gobj;

// The origin colours (badges, Raw view key names: mc2vr_origin_class), from the theme's colours so
// light and dark themes work; on a selected row the theme's colour (a selection background may be
// one of them). Everything else is the theme's own style classes (dim-label, caption, monospace).
const char *CSS = R"(
.origin-stock { color: alpha(currentColor, 0.55); }
.origin-parent { color: @warning_color; }
.origin-fragment { color: @theme_selected_bg_color; }
.origin-this { color: @success_color; font-weight: bold; }
row:selected .origin-parent, row:selected .origin-fragment, row:selected .origin-this { color: inherit; }
)";

struct Window {
    Project *project = nullptr;
    EditorOptions opt;
    Browser browser;
    GtkWidget *win = nullptr, *browser_w = nullptr, *notebook = nullptr, *stack = nullptr, *status = nullptr,
              *title = nullptr;
    std::map<std::string, GtkWidget *> editors;   // file -> its Mc2vrAssetEditor (the notebook page)
    GActionMap *actions = nullptr;                // the window (win.*)
    int observer = 0;
    bool closing = false;
    bool screenshot_started = false;
};

void close_now(Window *w);

void set_status(Window *w, const std::string &text)
{
    gtk_label_set_text(GTK_LABEL(w->status), text.c_str());
}

Mc2vrAssetEditor *current_editor(Window *w)
{
    int page = gtk_notebook_get_current_page(GTK_NOTEBOOK(w->notebook));
    if (page < 0)
        return nullptr;
    return MC2VR_ASSET_EDITOR(gtk_notebook_get_nth_page(GTK_NOTEBOOK(w->notebook), page));
}

void refresh_title(Window *w)
{
    std::string t = "MC2VR Asset Editor";
    Mc2vrAssetEditor *ed = current_editor(w);
    std::string file = ed ? mc2vr_asset_editor_get_file(ed) : "";
    if (ed)
        t = file + (mc2vr_asset_editor_get_dirty(ed) ? " *" : "") + " — " + t;
    std::vector<std::string> other = w->project->dirty_files();
    other.erase(std::remove(other.begin(), other.end(), file), other.end());
    if (!other.empty())
        t += "  (" + std::to_string(other.size()) + " other unsaved)";
    gtk_window_set_title(GTK_WINDOW(w->win), t.c_str());
    gtk_label_set_text(GTK_LABEL(w->title), t.c_str());
    gtk_stack_set_visible_child_name(GTK_STACK(w->stack), w->editors.empty() ? "empty" : "tabs");
    auto enable = [&](const char *name, bool on) {
        g_simple_action_set_enabled(G_SIMPLE_ACTION(g_action_map_lookup_action(w->actions, name)), on);
    };
    enable("save", ed && mc2vr_asset_editor_get_dirty(ed));
    enable("undo", ed && w->project->can_undo(file));
    enable("redo", ed && w->project->can_redo(file));
    enable("save-all", w->project->dirty());
    enable("close-tab", ed != nullptr);
}

// ---- tabs --------------------------------------------------------------------------------------

Window *window_of(gpointer self);

// The Window of a widget inside an Mc2vrEditorWindow (null if it is in none).
Window *window_of_widget(GtkWidget *widget)
{
    GtkRoot *root = gtk_widget_get_root(widget);
    return root && MC2VR_IS_EDITOR_WINDOW(root) ? window_of(root) : nullptr;
}

bool is_open(Window *w, Mc2vrAssetEditor *ed)
{
    auto it = w->editors.find(mc2vr_asset_editor_get_file(ed));
    return it != w->editors.end() && it->second == GTK_WIDGET(ed);
}

// The editor lets go of its document (pending refresh, components), leaves the notebook, then
// the Project closes (deletes) the document.
void remove_tab(Window *w, Mc2vrAssetEditor *ed, bool discard)
{
    std::string file = mc2vr_asset_editor_get_file(ed);
    w->editors.erase(file);
    mc2vr_asset_editor_close(ed);
    int page = gtk_notebook_page_num(GTK_NOTEBOOK(w->notebook), GTK_WIDGET(ed));
    if (page >= 0)
        gtk_notebook_remove_page(GTK_NOTEBOOK(w->notebook), page);   // the editor goes with its page
    try {
        w->project->close(file, discard);
    } catch (const std::exception &e) {
        set_status(w, e.what());
    }
    refresh_title(w);
}

// every tab's edit in progress into its document (before saving all / asking about unsaved edits)
void commit_all(Window *w)
{
    for (auto &[file, ed] : w->editors)
        mc2vr_asset_editor_commit(MC2VR_ASSET_EDITOR(ed));
}

void close_tab(Window *w, Mc2vrAssetEditor *ed)
{
    mc2vr_asset_editor_commit(ed);
    if (!mc2vr_asset_editor_get_dirty(ed)) {
        remove_tab(w, ed, false);
        return;
    }
    GtkAlertDialog *dlg = gtk_alert_dialog_new("Save changes to %s?", mc2vr_asset_editor_get_file(ed));
    const char *buttons[] = {"Cancel", "Discard", "Save", nullptr};
    gtk_alert_dialog_set_buttons(dlg, buttons);
    gtk_alert_dialog_set_cancel_button(dlg, 0);
    gtk_alert_dialog_set_default_button(dlg, 2);
    // the editor (held by the callback) leads back to the window, if it is still in one
    gtk_alert_dialog_choose(dlg, GTK_WINDOW(w->win), nullptr, +[](GObject *src, GAsyncResult *res, gpointer d) {
        auto *ed = MC2VR_ASSET_EDITOR(d);
        int choice = gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(src), res, nullptr);
        Window *w = window_of_widget(GTK_WIDGET(ed));
        if (w && choice == 2) {
            GError *err = nullptr;
            if (!mc2vr_asset_editor_save(ed, &err)) {
                set_status(w, std::string("not saved: ") + err->message);
                g_error_free(err);
                g_object_unref(ed);
                return;
            }
        }
        if (w && (choice == 1 || choice == 2) && is_open(w, ed))   // this editor, not a reopened one
            remove_tab(w, ed, true);
        g_object_unref(ed);
    }, g_object_ref(ed));
    g_object_unref(dlg);
}

GtkWidget *tab_label(GtkWidget *ed)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    GtkWidget *l = gtk_label_new("");
    g_object_bind_property(ed, "title", l, "label", G_BINDING_SYNC_CREATE);
    gtk_widget_set_tooltip_text(box, mc2vr_asset_editor_get_file(MC2VR_ASSET_EDITOR(ed)));
    gtk_box_append(GTK_BOX(box), l);
    GtkWidget *close = g::icon_button("window-close-symbolic", "Close (Ctrl+W)");
    // the theme's notebook close button: a flat circular icon button, styled by the theme in every
    // tab state (no CSS of ours); not focusable (a click doesn't take the focus from the editor)
    gtk_button_set_has_frame(GTK_BUTTON(close), FALSE);
    gtk_widget_add_css_class(close, "flat");
    gtk_widget_add_css_class(close, "circular");
    gtk_widget_set_focusable(close, FALSE);
    g_signal_connect_object(close, "clicked", G_CALLBACK(+[](GtkButton *b, gpointer ed) {
        if (Window *w = window_of_widget(GTK_WIDGET(b)))
            close_tab(w, MC2VR_ASSET_EDITOR(ed));
    }), ed, G_CONNECT_DEFAULT);
    gtk_box_append(GTK_BOX(box), close);
    return box;
}

// Shows `id` in the browser (in the root that lists it).
void reveal(Window *w, const std::string &id)
{
    for (std::size_t r = 0; r < w->browser.root_count(); r++)
        if (w->browser.find(r, id)) {
            mc2vr_asset_browser_reveal(MC2VR_ASSET_BROWSER(w->browser_w), guint(r), id.c_str());
            return;
        }
}

Mc2vrAssetEditor *open_asset(Window *w, const std::string &file, const std::string &host = {});

// A stock asset's override (created first if there is none), opened and shown in the browser.
void open_override(Window *w, const std::string &stock_id)
{
    std::optional<StockRef> ref = StockRef::parse(stock_id);
    if (!ref)
        return;
    try {
        bool exists = !w->project->override_of(*ref).empty();
        std::string file = w->project->create_override(*ref);
        if (open_asset(w, file)) {
            reveal(w, file);
            if (!exists)
                set_status(w, "created " + file);
        }
    } catch (const std::exception &e) {
        set_status(w, std::string("no override: ") + e.what());
    }
}

// The file's tab (focused if open, else a new one). `host`: a fragment's preview host (--host, for
// the files opened at start); one that doesn't include the fragment is reported, the tab opens.
// Once Project::open succeeded the document always gets its tab.
Mc2vrAssetEditor *open_asset(Window *w, const std::string &file, const std::string &host)
{
    if (auto it = w->editors.find(file); it != w->editors.end()) {
        gtk_notebook_set_current_page(GTK_NOTEBOOK(w->notebook), gtk_notebook_page_num(GTK_NOTEBOOK(w->notebook), it->second));
        return MC2VR_ASSET_EDITOR(it->second);
    }
    Document *doc;
    try {
        doc = &w->project->open(file);
    } catch (const std::exception &e) {
        set_status(w, e.what());
        return nullptr;
    }
    std::string status = "opened " + file;
    if (!host.empty() && doc->fragment()) {
        try {
            doc->set_preview_host(host);
        } catch (const std::exception &e) {
            status += "; not previewed on the host: " + std::string(e.what());
        }
    }
    if (doc->kind() == "animation") {
        if (w->opt.time)
            doc->set_time(*w->opt.time);
        if (!w->opt.seat.empty()) {
            try {
                SeatRef seat = w->project->driver_seat(w->opt.seat);
                if (w->opt.seat_index)
                    seat.seat = *w->opt.seat_index;
                doc->set_seat(seat);
            } catch (const std::exception &e) {
                status += "; not seated: " + std::string(e.what());
            }
        }
    }
    GtkWidget *ed = mc2vr_asset_editor_new(editor_type(doc->kind()), doc);
    w->editors[file] = ed;
    g_signal_connect(ed, "message", G_CALLBACK(+[](GtkWidget *, const char *text, gpointer d) {
        set_status(static_cast<Window *>(d), text);
    }), w);
    g_signal_connect_swapped(ed, "notify::dirty", G_CALLBACK(refresh_title), w);
    g_signal_connect(ed, "open-asset", G_CALLBACK(+[](GtkWidget *, const char *file, gpointer d) {
        auto *w = static_cast<Window *>(d);
        if (open_asset(w, file))
            reveal(w, file);
    }), w);
    int page = gtk_notebook_append_page(GTK_NOTEBOOK(w->notebook), ed, tab_label(ed));
    gtk_notebook_set_tab_reorderable(GTK_NOTEBOOK(w->notebook), ed, TRUE);
    gtk_notebook_set_current_page(GTK_NOTEBOOK(w->notebook), page);
    set_status(w, status);
    refresh_title(w);
    return MC2VR_ASSET_EDITOR(ed);
}

void on_change(Window *w, const Change &c)
{
    if (w->closing)
        return;
    Mc2vrChange change = c.type == Change::Type::Selection ? MC2VR_CHANGE_SELECTION
                         : c.type == Change::Type::Preview ? MC2VR_CHANGE_PREVIEW
                                                           : MC2VR_CHANGE_CONTENT;
    for (const std::string &f : c.affected)
        if (auto it = w->editors.find(f); it != w->editors.end())
            mc2vr_asset_editor_changed(MC2VR_ASSET_EDITOR(it->second), change);
    // a new file (created, or saved for the first time) shows in the browser, a dropped one goes
    if (c.type == Change::Type::Created || c.type == Change::Type::Saved || c.type == Change::Type::Removed)
        mc2vr_asset_browser_reload(MC2VR_ASSET_BROWSER(w->browser_w));
    if (c.type == Change::Type::Edited || c.type == Change::Type::Saved || c.type == Change::Type::Reverted)
        refresh_title(w);
}

// ---- actions (win.*) ---------------------------------------------------------------------------

void action_save(GSimpleAction *, GVariant *, gpointer self)
{
    Window *w = window_of(self);
    if (Mc2vrAssetEditor *ed = current_editor(w))
        gtk_widget_activate_action(GTK_WIDGET(ed), "editor.save", nullptr);
    refresh_title(w);
}

void action_save_all(GSimpleAction *, GVariant *, gpointer self)
{
    Window *w = window_of(self);
    commit_all(w);
    std::size_t n = w->project->dirty_files().size();
    try {
        w->project->save_all();
        set_status(w, "saved " + std::to_string(n) + (n == 1 ? " file" : " files"));
    } catch (const std::exception &e) {
        set_status(w, std::string("not saved: ") + e.what());
    }
    refresh_title(w);
}

// undo / redo of the shown tab (its editor.undo / editor.redo)
void action_undo(GSimpleAction *, GVariant *, gpointer self)
{
    if (Mc2vrAssetEditor *ed = current_editor(window_of(self)))
        gtk_widget_activate_action(GTK_WIDGET(ed), "editor.undo", nullptr);
}

void action_redo(GSimpleAction *, GVariant *, gpointer self)
{
    if (Mc2vrAssetEditor *ed = current_editor(window_of(self)))
        gtk_widget_activate_action(GTK_WIDGET(ed), "editor.redo", nullptr);
}

// The New asset dialog, starting on the category of `folder` (a browser folder: "rigs", ...).
void new_asset_dialog(Window *w, const std::string &folder)
{
    std::string category = folder.substr(0, folder.find('/'));
    GtkWidget *dlg = mc2vr_new_asset_dialog_new(w->project, category.c_str());
    g_signal_connect_object(dlg, "created", G_CALLBACK(+[](GtkWidget *, const char *file, gpointer win) {
        Window *w = window_of(win);
        set_status(w, std::string("created ") + file);
        open_asset(w, file);
        reveal(w, file);
    }), w->win, G_CONNECT_DEFAULT);
    modal::present(GTK_WINDOW(dlg), GTK_WIDGET(w->win));
}

// Ctrl+N: in the browser's shown folder
void action_new_asset(GSimpleAction *, GVariant *, gpointer self)
{
    Window *w = window_of(self);
    char *folder = nullptr;
    g_object_get(w->browser_w, "folder", &folder, nullptr);
    new_asset_dialog(w, folder ? folder : "");
    g_free(folder);
}

void action_close_tab(GSimpleAction *, GVariant *, gpointer self)
{
    Window *w = window_of(self);
    if (Mc2vrAssetEditor *ed = current_editor(w))
        close_tab(w, ed);
}

const GActionEntry ACTIONS[] = {
    {"save", action_save, nullptr, nullptr, nullptr, {}},
    {"save-all", action_save_all, nullptr, nullptr, nullptr, {}},
    {"close-tab", action_close_tab, nullptr, nullptr, nullptr, {}},
    {"undo", action_undo, nullptr, nullptr, nullptr, {}},
    {"redo", action_redo, nullptr, nullptr, nullptr, {}},
    {"new-asset", action_new_asset, nullptr, nullptr, nullptr, {}},
};

void close_now(Window *w)
{
    w->closing = true;
    gtk_window_destroy(GTK_WINDOW(w->win));
}

gboolean on_close_request(GtkWindow *, gpointer d)
{
    auto *w = static_cast<Window *>(d);
    if (!w->closing)
        commit_all(w);
    if (w->closing || !w->project->dirty() || !w->opt.screenshot.empty()) {
        w->closing = true;
        return FALSE;
    }
    GtkAlertDialog *dlg = gtk_alert_dialog_new("Unsaved changes");
    std::string detail;
    for (const std::string &f : w->project->dirty_files())
        detail += f + "\n";
    gtk_alert_dialog_set_detail(dlg, detail.c_str());
    const char *buttons[] = {"Cancel", "Discard", "Save all", nullptr};
    gtk_alert_dialog_set_buttons(dlg, buttons);
    gtk_alert_dialog_set_cancel_button(dlg, 0);
    gtk_alert_dialog_set_default_button(dlg, 2);
    gtk_alert_dialog_choose(dlg, GTK_WINDOW(w->win), nullptr, +[](GObject *src, GAsyncResult *res, gpointer d) {
        auto *w = static_cast<Window *>(d);
        int choice = gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(src), res, nullptr);
        if (choice == 2) {
            try {
                w->project->save_all();
            } catch (const std::exception &e) {
                set_status(w, std::string("not saved: ") + e.what());
                return;
            }
        }
        if (choice == 1 || choice == 2)
            close_now(w);
    }, w);
    g_object_unref(dlg);
    return TRUE;
}

// ---- screenshot (--screenshot) -----------------------------------------------------------------

void save_window_png(Window *w)
{
    int ww = gtk_widget_get_width(w->win), wh = gtk_widget_get_height(w->win);
    GdkPaintable *paint = gtk_widget_paintable_new(w->win);
    GtkSnapshot *snap = gtk_snapshot_new();
    gdk_paintable_snapshot(paint, GDK_SNAPSHOT(snap), ww, wh);
    if (GskRenderNode *node = gtk_snapshot_free_to_node(snap)) {
        graphene_rect_t r = GRAPHENE_RECT_INIT(0, 0, float(ww), float(wh));
        GdkTexture *t = gsk_renderer_render_texture(gtk_native_get_renderer(GTK_NATIVE(w->win)), node, &r);
        std::string out = w->opt.screenshot + ".window.png";
        gdk_texture_save_to_png(t, out.c_str());
        g_object_unref(t);
        gsk_render_node_unref(node);
        g_printerr("mc2vr_editor: screenshot %s written (%dx%d); status: %s\n", out.c_str(), ww, wh,
                   gtk_label_get_text(GTK_LABEL(w->status)));
    }
    g_object_unref(paint);
}

// the window once the shown frame is on screen, then quit
void finish_screenshot(Window *w, guint delay_ms)
{
    g_timeout_add(delay_ms, +[](gpointer d) -> gboolean {
        auto *w = static_cast<Window *>(d);
        save_window_png(w);
        close_now(w);
        return G_SOURCE_REMOVE;
    }, w);
}

void on_frame_rendered(Mc2vrViewport *vp, int width, int height, gpointer d)
{
    auto *w = static_cast<Window *>(d);
    if (w->screenshot_started)
        return;
    w->screenshot_started = true;
    std::size_t stride = std::size_t(width) * 4;
    std::vector<unsigned char> px(stride * std::size_t(height)), flipped(px.size());
    glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    for (int y = 0; y < height; y++)
        std::copy_n(&px[std::size_t(height - 1 - y) * stride], stride, &flipped[std::size_t(y) * stride]);
    GBytes *bytes = g_bytes_new(flipped.data(), flipped.size());
    GdkTexture *tex = gdk_memory_texture_new(width, height, GDK_MEMORY_R8G8B8A8, bytes, stride);
    bool ok = gdk_texture_save_to_png(tex, w->opt.screenshot.c_str());
    g_object_unref(tex);
    g_bytes_unref(bytes);
    g_printerr("mc2vr_editor: screenshot %s %s (%dx%d); %s\n", w->opt.screenshot.c_str(), ok ? "written" : "FAILED", width,
               height, mc2vr_viewport_get_status(vp));
    finish_screenshot(w, 400);
}

void start_screenshot(Window *w)
{
    Mc2vrAssetEditor *ed = current_editor(w);
    GtkWidget *vp = ed ? mc2vr_asset_editor_get_viewport(ed) : nullptr;
    if (vp) {
        g_signal_connect(vp, "frame-rendered", G_CALLBACK(on_frame_rendered), w);
    } else {
        w->screenshot_started = true;
        finish_screenshot(w, 1500);
    }
}

// Builds the window's content over the project (once, from _new).
void setup(Window *w, Project &project, const EditorOptions &opt)
{
    w->project = &project;
    w->opt = opt;
    w->browser.add_root(std::make_unique<AssetDirSource>(project));
    if (project.paths().game_data)
        w->browser.add_root(std::make_unique<StockSource>(project));

    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_string(css, CSS);
    gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(css),
                                               GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    gtk_window_set_default_size(GTK_WINDOW(w->win), 1600, 950);
    g_signal_connect(w->win, "close-request", G_CALLBACK(on_close_request), w);
    w->observer = project.subscribe([w](const Change &c) { on_change(w, c); });

    GtkWidget *header = gtk_header_bar_new();
    w->title = gtk_label_new("MC2VR Asset Editor");
    gtk_header_bar_set_title_widget(GTK_HEADER_BAR(header), w->title);
    GtkWidget *save_all = gtk_button_new_with_label("Save all");
    gtk_actionable_set_action_name(GTK_ACTIONABLE(save_all), "win.save-all");
    gtk_widget_set_tooltip_text(save_all, "Save all (Ctrl+Shift+S)");
    gtk_header_bar_pack_start(GTK_HEADER_BAR(header), save_all);
    gtk_window_set_titlebar(GTK_WINDOW(w->win), header);

    w->browser_w = mc2vr_asset_browser_new(&w->browser);
    gtk_widget_set_size_request(w->browser_w, 280, -1);
    g_signal_connect(w->browser_w, "asset-activated", G_CALLBACK(+[](GtkWidget *, guint, const char *id, gpointer d) {
        open_asset(static_cast<Window *>(d), id);
    }), w);
    g_signal_connect(w->browser_w, "override", G_CALLBACK(+[](GtkWidget *, guint, const char *id, gpointer d) {
        open_override(static_cast<Window *>(d), id);
    }), w);
    g_signal_connect(w->browser_w, "new-asset", G_CALLBACK(+[](GtkWidget *, guint, const char *folder, gpointer d) {
        new_asset_dialog(static_cast<Window *>(d), folder);
    }), w);
    g_signal_connect(w->browser_w, "message", G_CALLBACK(+[](GtkWidget *, const char *text, gpointer d) {
        set_status(static_cast<Window *>(d), text);
    }), w);

    w->notebook = gtk_notebook_new();
    gtk_notebook_set_scrollable(GTK_NOTEBOOK(w->notebook), TRUE);
    g_signal_connect(w->notebook, "switch-page", G_CALLBACK(+[](GtkNotebook *, GtkWidget *, guint, gpointer d) {
        auto *w = static_cast<Window *>(d);
        if (w->closing)
            return;
        // switch-page runs before the page is current: the title after
        g_idle_add_once(+[](gpointer d) { refresh_title(static_cast<Window *>(d)); }, w);
    }), w);
    GtkWidget *empty = g::label("Double-click an asset to open it", "dim-label", 0.5f);
    w->stack = gtk_stack_new();
    gtk_stack_add_named(GTK_STACK(w->stack), empty, "empty");
    gtk_stack_add_named(GTK_STACK(w->stack), w->notebook, "tabs");
    gtk_widget_set_hexpand(w->stack, TRUE);
    gtk_widget_set_vexpand(w->stack, TRUE);

    GtkWidget *outer = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_paned_set_start_child(GTK_PANED(outer), w->browser_w);
    gtk_paned_set_end_child(GTK_PANED(outer), w->stack);
    gtk_paned_set_resize_start_child(GTK_PANED(outer), FALSE);
    gtk_paned_set_shrink_start_child(GTK_PANED(outer), FALSE);
    w->status = g::label("");
    gtk_label_set_ellipsize(GTK_LABEL(w->status), PANGO_ELLIPSIZE_END);
    gtk_widget_set_margin_start(w->status, 8);
    gtk_widget_set_margin_top(w->status, 2);
    gtk_widget_set_margin_bottom(w->status, 4);
    GtkWidget *body = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append(GTK_BOX(body), outer);
    gtk_box_append(GTK_BOX(body), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
    gtk_box_append(GTK_BOX(body), w->status);
    gtk_window_set_child(GTK_WINDOW(w->win), body);

    set_status(w, "Game data: " + (project.paths().game_data ? project.paths().game_data->string() : std::string("(none)")));
    for (const std::string &f : opt.open_files)
        open_asset(w, f, opt.host);
    w->opt.time.reset();   // only the animations opened at start
    w->opt.seat.clear();
    if (!opt.open_files.empty())
        reveal(w, opt.open_files.back());
    refresh_title(w);
    if (!opt.screenshot.empty())
        start_screenshot(w);
}

}  // namespace

}  // namespace mc2vr::editor

using namespace mc2vr::editor;

struct _Mc2vrEditorWindow {
    GtkApplicationWindow parent_instance;
    Window *w;
};

G_DEFINE_FINAL_TYPE(Mc2vrEditorWindow, mc2vr_editor_window, GTK_TYPE_APPLICATION_WINDOW)

namespace mc2vr::editor {
namespace {
Window *window_of(gpointer self)
{
    return MC2VR_EDITOR_WINDOW(self)->w;
}
}  // namespace
}  // namespace mc2vr::editor

static void mc2vr_editor_window_init(Mc2vrEditorWindow *self)
{
    self->w = new Window;
    self->w->win = GTK_WIDGET(self);
    self->w->actions = G_ACTION_MAP(self);
    g_action_map_add_action_entries(G_ACTION_MAP(self), ACTIONS, G_N_ELEMENTS(ACTIONS), self);
}

static void mc2vr_editor_window_dispose(GObject *obj)
{
    Window *w = MC2VR_EDITOR_WINDOW(obj)->w;
    w->closing = true;
    if (w->project && w->observer) {
        w->project->unsubscribe(w->observer);
        w->observer = 0;
    }
    // the editors let go of their documents (the Project outlives the window)
    for (auto &[file, ed] : w->editors)
        mc2vr_asset_editor_close(MC2VR_ASSET_EDITOR(ed));
    w->editors.clear();
    G_OBJECT_CLASS(mc2vr_editor_window_parent_class)->dispose(obj);
}

static void mc2vr_editor_window_finalize(GObject *obj)
{
    delete MC2VR_EDITOR_WINDOW(obj)->w;
    G_OBJECT_CLASS(mc2vr_editor_window_parent_class)->finalize(obj);
}

static void mc2vr_editor_window_class_init(Mc2vrEditorWindowClass *klass)
{
    G_OBJECT_CLASS(klass)->dispose = mc2vr_editor_window_dispose;
    G_OBJECT_CLASS(klass)->finalize = mc2vr_editor_window_finalize;
}

GtkWidget *mc2vr_editor_window_new(GtkApplication *app, Project *project, const EditorOptions &opt)
{
    static const struct {
        const char *action;
        const char *accels[3];
    } accels[] = {
        {"win.save", {"<Control>s", nullptr}},
        {"win.save-all", {"<Control><Shift>s", nullptr}},
        {"win.close-tab", {"<Control>w", nullptr}},
        {"win.undo", {"<Control>z", nullptr}},
        {"win.redo", {"<Control><Shift>z", "<Control>y"}},
        {"win.new-asset", {"<Control>n", nullptr}},
    };
    for (const auto &a : accels)
        gtk_application_set_accels_for_action(app, a.action, a.accels);
    auto *self = MC2VR_EDITOR_WINDOW(g_object_new(MC2VR_TYPE_EDITOR_WINDOW, "application", app, nullptr));
    setup(self->w, *project, opt);
    return GTK_WIDGET(self);
}
