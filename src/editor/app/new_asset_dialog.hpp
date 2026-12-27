// Mc2vrNewAssetDialog (docs/editor.md "New files"): a modal dialog (app/modal) asking for a new
// asset file's category, kind (one the category holds), name and optional `inherits` (the kinds
// that inherit: assets::inherits); Create (or Enter) writes it (Project::create: checked,
// canonical form) and closes, a refusal shows in the dialog.
//   signal "created" (string file: "templates/My Thing.toml")
#pragma once

#include <gtk/gtk.h>

#include "editor/model/project.hpp"

G_BEGIN_DECLS

#define MC2VR_TYPE_NEW_ASSET_DIALOG (mc2vr_new_asset_dialog_get_type())
G_DECLARE_FINAL_TYPE(Mc2vrNewAssetDialog, mc2vr_new_asset_dialog, MC2VR, NEW_ASSET_DIALOG, GtkWindow)

// `project` must outlive the dialog. `category` preselects one ("" = the first). Shown with
// modal::present.
GtkWidget *mc2vr_new_asset_dialog_new(mc2vr::editor::Project *project, const char *category);

G_END_DECLS
