// Mc2vrBrowserItem (docs/editor.md "Widgets"): one row of the asset browser's list models, a folder
// of a root or an asset in it. Immutable, made from the Browser's data (FolderNode / BrowserEntry)
// so the rows carry what they show and what opens them, per item (a read-only root's items say so).
//   properties (read-only) "root" (uint), "is-folder" (boolean), "path" (string: the folder's path;
//              an asset's folder), "id" (string: what opens an asset, "" for a folder), "name",
//              "asset-kind" (string: "model", ...; "" for a folder), "read-only" (boolean),
//              "override-file" (string: a stock asset's override in the asset dir, "" = none),
//              "icon-name" (string)
#pragma once

#include <gtk/gtk.h>

#include "editor/model/browser.hpp"

G_BEGIN_DECLS

#define MC2VR_TYPE_BROWSER_ITEM (mc2vr_browser_item_get_type())
G_DECLARE_FINAL_TYPE(Mc2vrBrowserItem, mc2vr_browser_item, MC2VR, BROWSER_ITEM, GObject)

Mc2vrBrowserItem *mc2vr_browser_item_new_folder(guint root, const mc2vr::editor::FolderNode &node, gboolean read_only);
Mc2vrBrowserItem *mc2vr_browser_item_new_asset(guint root, const mc2vr::editor::BrowserEntry &entry, gboolean read_only);

guint mc2vr_browser_item_get_root(Mc2vrBrowserItem *self);
gboolean mc2vr_browser_item_is_folder(Mc2vrBrowserItem *self);
const char *mc2vr_browser_item_get_path(Mc2vrBrowserItem *self);
const char *mc2vr_browser_item_get_id(Mc2vrBrowserItem *self);
const char *mc2vr_browser_item_get_name(Mc2vrBrowserItem *self);
const char *mc2vr_browser_item_get_asset_kind(Mc2vrBrowserItem *self);
gboolean mc2vr_browser_item_get_read_only(Mc2vrBrowserItem *self);
const char *mc2vr_browser_item_get_override_file(Mc2vrBrowserItem *self);
const char *mc2vr_browser_item_get_icon_name(Mc2vrBrowserItem *self);

G_END_DECLS
