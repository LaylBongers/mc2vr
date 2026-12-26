// Mc2vrAssetBrowser (docs/editor.md "Widgets"): the asset browser over a Browser (the GTK-free
// roots, folder trees and listings), a file browser. Top: the folder tree of every root
// (collapsible); bottom: what is directly in the selected folder (its subfolders, then its assets
// with their kind; Mc2vrBrowserItem rows), filtered by name by a search entry.
//   signals  "asset-activated" (guint root, string id): an asset double-clicked / Enter (a folder
//            row opens the folder instead)
//   properties "folder" (string, read-only: the selected folder, "" = a root), "root" (uint)
#pragma once

#include <gtk/gtk.h>

#include "editor/model/browser.hpp"

G_BEGIN_DECLS

#define MC2VR_TYPE_ASSET_BROWSER (mc2vr_asset_browser_get_type())
G_DECLARE_FINAL_TYPE(Mc2vrAssetBrowser, mc2vr_asset_browser, MC2VR, ASSET_BROWSER, GtkWidget)

// `browser` must outlive the widget.
GtkWidget *mc2vr_asset_browser_new(mc2vr::editor::Browser *browser);
// Rescans the roots and rebuilds tree and list (keeps the selected folder if it still exists).
void mc2vr_asset_browser_reload(Mc2vrAssetBrowser *self);
// Selects the folder holding `id` (expanding its ancestors) and the entry in the list.
void mc2vr_asset_browser_reveal(Mc2vrAssetBrowser *self, guint root, const char *id);

G_END_DECLS
