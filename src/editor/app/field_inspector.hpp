// Mc2vrFieldInspector (docs/editor.md "Widgets"): a component (Mc2vrComponent) inspecting one
// item of a domain view, the one "key" names (bound to an outline's "selected"): a header (title,
// subtitle, source badge) and its fields (Mc2vrFieldList: editable ones in the document's layer,
// reference values with an open button). What it shows comes from an InspectSource (the model:
// inspect(doc.model_materials(), key), ...). A content change refreshes it in place.
//   properties "key" (string: the inspected item, "" = none)
#pragma once

#include <gtk/gtk.h>

#include <functional>

#include "editor/model/outline.hpp"

namespace mc2vr::editor {
using InspectSource = std::function<Inspected(const Document &, const std::string &key)>;
}

G_BEGIN_DECLS

#define MC2VR_TYPE_FIELD_INSPECTOR (mc2vr_field_inspector_get_type())
G_DECLARE_FINAL_TYPE(Mc2vrFieldInspector, mc2vr_field_inspector, MC2VR, FIELD_INSPECTOR, GtkWidget)

// `none`: what it says when nothing is selected ("Select a material").
GtkWidget *mc2vr_field_inspector_new(mc2vr::editor::Document *doc, mc2vr::editor::InspectSource source,
                                     const char *none);

G_END_DECLS
