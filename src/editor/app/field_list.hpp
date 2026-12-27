// Mc2vrFieldList (docs/editor.md "Widgets"): an inspector's values (Fields of a domain view) as
// rows: name, value (an Mc2vrValueEditor: the widget of the field's type, disabled where it isn't
// editable in the document's layer; a reference's Open button is its own), reset (a key of this
// file: inherit it again), and a source badge (its provenance; the full source in
// the tooltip). An edit sets the value (Document::set_property). Setting fields with the same key
// paths again updates the rows in place (typing and a pending spin change kept); other fields
// replace them, a pending change of the old rows sent first.
//   signals "message" (string: a refused edit), "open-asset" (string: a document id),
//   "previewing" (pointers: const KeyPath *, const std::vector<double> *: a value editor's change in
//   progress)
#pragma once

#include <gtk/gtk.h>

#include <vector>

#include "editor/model/project.hpp"

G_BEGIN_DECLS

#define MC2VR_TYPE_FIELD_LIST (mc2vr_field_list_get_type())
G_DECLARE_FINAL_TYPE(Mc2vrFieldList, mc2vr_field_list, MC2VR, FIELD_LIST, GtkWidget)

GtkWidget *mc2vr_field_list_new(mc2vr::editor::Document *doc);
void mc2vr_field_list_set_fields(Mc2vrFieldList *self, const std::vector<mc2vr::editor::Field> &fields);
// Sends the rows' pending spin changes now.
void mc2vr_field_list_commit(Mc2vrFieldList *self);

G_END_DECLS

