// Mc2vrHostPicker (docs/editor.md "Widgets"): a component (Mc2vrComponent) choosing a fragment's
// preview host, one of the assets including it (Document::set_preview_host; a list picker of them,
// listed in the tooltip): "Preview on [host ✎]", in the toolbar of every fragment's editor.
#pragma once

#include <gtk/gtk.h>

#include "editor/model/project.hpp"

G_BEGIN_DECLS

#define MC2VR_TYPE_HOST_PICKER (mc2vr_host_picker_get_type())
G_DECLARE_FINAL_TYPE(Mc2vrHostPicker, mc2vr_host_picker, MC2VR, HOST_PICKER, GtkWidget)

GtkWidget *mc2vr_host_picker_new(mc2vr::editor::Document *doc);

G_END_DECLS
