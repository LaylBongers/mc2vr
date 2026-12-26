// Mc2vrNewAssetDialog (docs/editor.md "New files"): a modal GtkWindow asking for a new asset
// file's category, kind (one the category holds), name and optional `inherits`; Create writes it
// (Project::create: checked, canonical form) and closes, a refusal shows in the dialog.
//   signal "created" (string file: "templates/My Thing.toml")
#pragma once

#include <gtk/gtk.h>

#include "editor/model/project.hpp"

G_BEGIN_DECLS

#define MC2VR_TYPE_NEW_ASSET_DIALOG (mc2vr_new_asset_dialog_get_type())
G_DECLARE_FINAL_TYPE(Mc2vrNewAssetDialog, mc2vr_new_asset_dialog, MC2VR, NEW_ASSET_DIALOG, GtkWindow)

// `project` must outlive the dialog. `category` preselects one ("" = the first).
GtkWidget *mc2vr_new_asset_dialog_new(GtkWindow *parent, mc2vr::editor::Project *project, const char *category);

G_END_DECLS
