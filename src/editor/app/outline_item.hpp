// Mc2vrOutlineItem (docs/editor.md "Widgets"): one row of an outline's tree model (Mc2vrOutline),
// an OutlineEntry of the model: its key (the identity: fixed), label, detail, icon, provenance, and
// for an entry with children a GListStore of items (the GtkTreeListModel's child model). Updated
// in place (mc2vr_outline_item_update notifies what changed), so a refresh keeps the rows.
//   properties (read-only) "key", "label", "detail", "icon-name", "source", "marker",
//              "marker-tooltip" (strings), "origin" (int: mc2vr::editor::Origin)
#pragma once

#include <gtk/gtk.h>

#include "editor/model/outline.hpp"

G_BEGIN_DECLS

#define MC2VR_TYPE_OUTLINE_ITEM (mc2vr_outline_item_get_type())
G_DECLARE_FINAL_TYPE(Mc2vrOutlineItem, mc2vr_outline_item, MC2VR, OUTLINE_ITEM, GObject)

// The item of `entry`, its children too.
Mc2vrOutlineItem *mc2vr_outline_item_new(const mc2vr::editor::OutlineEntry &entry);
// Takes the entry's state (the same key and the same children keys, recursively), notifying what
// changed.
void mc2vr_outline_item_update(Mc2vrOutlineItem *self, const mc2vr::editor::OutlineEntry &entry);

const mc2vr::editor::OutlineEntry &mc2vr_outline_item_get_entry(Mc2vrOutlineItem *self);
// The children (owned by the item), null for an entry without any.
GListStore *mc2vr_outline_item_get_children(Mc2vrOutlineItem *self);

G_END_DECLS
