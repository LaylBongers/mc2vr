// Mc2vrAssetPicker (docs/editor.md "Field types"): a modal window choosing one asset of given
// kinds, ours and stock: an Mc2vrAssetBrowser in picker mode over a Browser of its own (the
// project's asset directory and stock roots), Cancel / Choose (or a double-click). It closes
// after a choice.
//   signals "picked" (pointer: const BrowserEntry *, valid during the emission)
#pragma once

#include <gtk/gtk.h>

#include <string>
#include <vector>

#include "editor/model/project.hpp"

G_BEGIN_DECLS

#define MC2VR_TYPE_ASSET_PICKER (mc2vr_asset_picker_get_type())
G_DECLARE_FINAL_TYPE(Mc2vrAssetPicker, mc2vr_asset_picker, MC2VR, ASSET_PICKER, GtkWindow)

GtkWidget *mc2vr_asset_picker_new(const mc2vr::editor::Project &project, const std::vector<std::string> &kinds,
                                  const char *title);

G_END_DECLS
