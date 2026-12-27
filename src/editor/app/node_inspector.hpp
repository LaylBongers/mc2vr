// Mc2vrNodeInspector (docs/editor.md "Widgets"): a component (Mc2vrComponent) inspecting the
// document's selected node (Document::selected_node; picked in the node tree or the viewport):
// its name and hash, kind (bone / hardpoint), parent, provenance, and its resolved fields, each
// with a source badge (an Mc2vrFieldList). A hardpoint of the document's layer has its offset /
// rotation as vec3 fields: a change in progress previews (Document::preview_hardpoint: the view
// only), its end is one edit (the value editor's commit: one undo step). A gizmo drag's preview
// shows in those fields live.
#pragma once

#include <gtk/gtk.h>

#include "editor/model/project.hpp"

G_BEGIN_DECLS

#define MC2VR_TYPE_NODE_INSPECTOR (mc2vr_node_inspector_get_type())
G_DECLARE_FINAL_TYPE(Mc2vrNodeInspector, mc2vr_node_inspector, MC2VR, NODE_INSPECTOR, GtkWidget)

GtkWidget *mc2vr_node_inspector_new(mc2vr::editor::Document *doc);

G_END_DECLS
