// Mc2vrPropertyItem (docs/editor.md "Widgets"): one row of the properties panel's tree model, a
// resolved key of a document: its key path (the identity: fixed), name, value (inline TOML),
// provenance (origin, source), editability, and for a table its children (a GListStore of items,
// the GtkTreeListModel's child model). Updated in place (mc2vr_property_item_update notifies the
// properties that changed), so a refresh keeps the row widgets, their focus and the expansion.
// General on purpose: the base of a future template-rows editor.
//   properties (read-only) "key" (string: the dotted key path), "name", "value" (also notified
//              for the shown form and the reference link), "origin"
//              (int: mc2vr::editor::Origin), "source", "editable", "is-table", "is-rows",
//              "overridden" (booleans)
#pragma once

#include <gtk/gtk.h>

#include "editor/model/project.hpp"

G_BEGIN_DECLS

#define MC2VR_TYPE_PROPERTY_ITEM (mc2vr_property_item_get_type())
G_DECLARE_FINAL_TYPE(Mc2vrPropertyItem, mc2vr_property_item, MC2VR, PROPERTY_ITEM, GObject)

Mc2vrPropertyItem *mc2vr_property_item_new(const mc2vr::editor::PropertyRow &row);
// Takes the row's state (the same key path), notifying what changed.
void mc2vr_property_item_update(Mc2vrPropertyItem *self, const mc2vr::editor::PropertyRow &row);

const mc2vr::editor::PropertyRow &mc2vr_property_item_get_row(Mc2vrPropertyItem *self);
const mc2vr::editor::KeyPath &mc2vr_property_item_get_path(Mc2vrPropertyItem *self);
// A table's children (owned by the item), null for a leaf.
GListStore *mc2vr_property_item_get_children(Mc2vrPropertyItem *self);

G_END_DECLS
