// Mc2vrReferenceList (docs/editor.md "References"): a References field's value (the widget
// Mc2vrValueEditor shows for the type) as one pick-button control: the summary (None, the one
// item's name, or the names) with × clearing the whole list; a click opens the list editor (a
// popover: a pick button per item, a click picking its replacement, ↗ / up / down / remove
// joined; Add, the field's picker). Each change writes the whole list. Locked: the summary as a
// dim label.
//   signals "edited" (pointer: const Value *, the whole new list), "open-asset" (string: a document id),
//   "message" (string)
#pragma once

#include <gtk/gtk.h>

#include "editor/model/project.hpp"

G_BEGIN_DECLS

#define MC2VR_TYPE_REFERENCE_LIST (mc2vr_reference_list_get_type())
G_DECLARE_FINAL_TYPE(Mc2vrReferenceList, mc2vr_reference_list, MC2VR, REFERENCE_LIST, GtkWidget)

GtkWidget *mc2vr_reference_list_new(const mc2vr::editor::Document *doc);
void mc2vr_reference_list_set_field(Mc2vrReferenceList *self, const mc2vr::editor::Field &field);

G_END_DECLS
