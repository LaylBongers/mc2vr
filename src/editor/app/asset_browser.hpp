// Mc2vrAssetBrowser (docs/editor.md "Widgets"): the asset browser over a Browser (the GTK-free
// roots, folder trees and listings), a file browser. Top: the folder tree of every root
// (collapsible); bottom: what is directly in the selected folder (its subfolders, then its assets
// with their kind; Mc2vrBrowserItem rows) and a search with a scope toggle: local filters that
// list by name, global lists the matching folders and assets of every root (where each is shown);
// the scope is kept for the session.
//   signals  "asset-activated" (guint root, string id): an asset double-clicked / Enter (a folder
//            row opens the folder instead); "new-asset" (guint root, string folder): New asset
//            asked for in that folder; "override" (guint root, string id): a read-only (stock)
//            asset's override asked for (created if there is none, then opened); "message"
//            (string: a status text)
//   actions  browser.new-asset, browser.open-in-file-browser (GtkFileLauncher: an asset's folder
//            with it selected, a folder itself), browser.create-override / browser.open-override
//            (emit "override"; a read-only root's asset, the one that applies shown): the
//            right-click menu of the tree and the list, for the row under the pointer (else the
//            shown folder); new-asset off in a read-only root, open off where the root has no
//            disk path (BrowserSource::disk_path)
//   properties "folder" (string, read-only: the selected folder, "" = a root), "root" (uint)
// Picker mode (_set_picker, the asset picker's): the same browser (its Browser filtered to the
// picker's kinds: BrowserFilter), the search starting global, Enter in it the dialog's default.
#pragma once

#include <gtk/gtk.h>

#include <string>
#include <vector>

#include "editor/model/browser.hpp"

G_BEGIN_DECLS

#define MC2VR_TYPE_ASSET_BROWSER (mc2vr_asset_browser_get_type())
G_DECLARE_FINAL_TYPE(Mc2vrAssetBrowser, mc2vr_asset_browser, MC2VR, ASSET_BROWSER, GtkWidget)

// `browser` must outlive the widget.
GtkWidget *mc2vr_asset_browser_new(mc2vr::editor::Browser *browser);
// Rescans the roots; if a listing changed, rebuilds tree and list (keeps the selected folder if it
// still exists).
void mc2vr_asset_browser_reload(Mc2vrAssetBrowser *self);
// Selects the folder holding `id` (expanding its ancestors) and the entry in the list.
void mc2vr_asset_browser_reveal(Mc2vrAssetBrowser *self, guint root, const char *id);
void mc2vr_asset_browser_set_picker(Mc2vrAssetBrowser *self);
// The asset selected in the list; false if none (or a folder).
bool mc2vr_asset_browser_get_selected(Mc2vrAssetBrowser *self, guint *root, std::string *id);
GtkWidget *mc2vr_asset_browser_get_search(Mc2vrAssetBrowser *self);

G_END_DECLS
