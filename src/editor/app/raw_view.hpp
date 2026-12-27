// Mc2vrRawView (docs/editor.md "Raw view"): a component (Mc2vrComponent) showing a Document's
// resolved keys (our TOML format, not the engine's structure: the domain views are the main UI)
// with provenance as a tree (GtkListView over a GtkTreeListModel
// of Mc2vrPropertyItem), filtered by a search entry (filter_properties: matches and their
// ancestors). The layer's leaves are editable (Enter sets the TOML value in this file; leaving
// the entry drops what was typed), keys of this file can be reset (inherited again). A content
// change updates the items in place, diffed by key path: the rows, an entry being typed in and
// the expansion survive. Selection / preview changes are ignored; a hidden Raw view refreshes when
// shown.
#pragma once

#include <gtk/gtk.h>

#include "editor/model/project.hpp"

G_BEGIN_DECLS

#define MC2VR_TYPE_RAW_VIEW (mc2vr_raw_view_get_type())
G_DECLARE_FINAL_TYPE(Mc2vrRawView, mc2vr_raw_view, MC2VR, RAW_VIEW, GtkWidget)

GtkWidget *mc2vr_raw_view_new(mc2vr::editor::Document *doc);

G_END_DECLS
