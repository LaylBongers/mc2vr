// Mc2vrNodePicker (docs/editor.md "References"): a modal dialog (app/modal) choosing a node of a model for a
// Node reference: the model (the first of Document::node_hosts; where the field doesn't fix it, a
// pick button choosing another with the asset picker),
// which nodes (all / bones / hardpoints), the node tree (an Mc2vrOutline with its filter box),
// Cancel / Choose (or a double-click / Enter on a node: the outline's "activated"). It closes
// after a choice.
//   signals "picked" (string: the node's name)
#pragma once

#include <gtk/gtk.h>

#include "editor/model/project.hpp"

G_BEGIN_DECLS

#define MC2VR_TYPE_NODE_PICKER (mc2vr_node_picker_get_type())
G_DECLARE_FINAL_TYPE(Mc2vrNodePicker, mc2vr_node_picker, MC2VR, NODE_PICKER, GtkWindow)

GtkWidget *mc2vr_node_picker_new(const mc2vr::editor::Document *doc, const mc2vr::editor::Field &field);

G_END_DECLS
