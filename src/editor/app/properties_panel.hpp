// Mc2vrPropertiesPanel (docs/editor.md "Widgets"): a component (Mc2vrComponent) showing a
// Document's resolved properties with provenance as a tree (GtkListView over a GtkTreeListModel
// of Mc2vrPropertyItem), filtered by a search entry (filter_properties: matches and their
// ancestors). The layer's leaves are editable (Enter sets the TOML value in this file; leaving
// the entry drops what was typed), keys of this file can be reset (inherited again). A content
// change updates the items in place, diffed by key path: the rows, an entry being typed in and
// the expansion survive. Selection / preview changes are ignored.
#pragma once

#include <gtk/gtk.h>

#include "editor/model/project.hpp"

G_BEGIN_DECLS

#define MC2VR_TYPE_PROPERTIES_PANEL (mc2vr_properties_panel_get_type())
G_DECLARE_FINAL_TYPE(Mc2vrPropertiesPanel, mc2vr_properties_panel, MC2VR, PROPERTIES_PANEL, GtkWidget)

GtkWidget *mc2vr_properties_panel_new(mc2vr::editor::Document *doc);

G_END_DECLS
