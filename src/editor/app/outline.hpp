// Mc2vrOutline (docs/editor.md "Widgets"): a component (Mc2vrComponent) listing a domain view of a
// Document as a tree (GtkListView over a GtkTreeListModel of Mc2vrOutlineItem, single selection):
// the node tree, the material list, the component list. What it lists comes from an
// OutlineSource (the model: outline_of(doc.model_nodes()), ...); a filter box keeps the matches
// and their ancestors. A content change updates the rows in place when the keys are the same,
// else rebuilds them keeping the user's collapsed rows (rows start expanded) and the selection.
//   properties "selected" (string: the selected entry's key, "" = none; read-write),
//              "follow-document" (boolean, construct-only: the selection is the document's
//              selected node, both ways: Document::select_node / a Selection change)
//   signal "activated" (string: the row's key): a row double-clicked or Enter on it
#pragma once

#include <gtk/gtk.h>

#include <functional>

#include "editor/model/outline.hpp"

namespace mc2vr::editor {
using OutlineSource = std::function<Outline(const Document &)>;
}

G_BEGIN_DECLS

#define MC2VR_TYPE_OUTLINE (mc2vr_outline_get_type())
G_DECLARE_FINAL_TYPE(Mc2vrOutline, mc2vr_outline, MC2VR, OUTLINE, GtkWidget)

GtkWidget *mc2vr_outline_new(mc2vr::editor::Document *doc, mc2vr::editor::OutlineSource source,
                             const char *filter_placeholder, gboolean follow_document);
const char *mc2vr_outline_get_selected(Mc2vrOutline *self);
void mc2vr_outline_set_selected(Mc2vrOutline *self, const char *key);

G_END_DECLS
