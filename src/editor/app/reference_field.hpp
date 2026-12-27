// Mc2vrReferenceField (docs/editor.md "References"): a Reference or Name field's value (the widget
// Mc2vrValueEditor shows for those types): a label with the resolved name, a hash dimmed after it
// (hash / id storage; unresolved: the hash; unbound: "None"), Choose… (a Reference: the picker of
// its target: Mc2vrAssetPicker, Mc2vrNodePicker, Mc2vrListPicker) or Edit (a Name: a "name or 8 hex
// digits" dialog: app/modal), Clear (to None, where the field may be unbound), Open (an asset: its document;
// a node: selected in its model's open document). A locked field keeps the label and Open.
// Item mode (a References item, Mc2vrReferenceList's rows): a pick goes out as "picked" with the
// raw value; extra buttons (up / down / remove) can be joined to the group.
//   signals "edited" (pointer: const Value *, the new value), "picked" (string: item mode's raw value), "open-asset"
//   (string: a document id), "message" (string)
#pragma once

#include <gtk/gtk.h>

#include <functional>
#include <string>

#include "editor/model/project.hpp"

G_BEGIN_DECLS

#define MC2VR_TYPE_REFERENCE_FIELD (mc2vr_reference_field_get_type())
G_DECLARE_FINAL_TYPE(Mc2vrReferenceField, mc2vr_reference_field, MC2VR, REFERENCE_FIELD, GtkWidget)

GtkWidget *mc2vr_reference_field_new(const mc2vr::editor::Document *doc);
void mc2vr_reference_field_set_field(Mc2vrReferenceField *self, const mc2vr::editor::Field &field);
void mc2vr_reference_field_set_item_mode(Mc2vrReferenceField *self, gboolean item);
// Joins an icon button to the field's group (shown while the field is choosable); returns it.
GtkWidget *mc2vr_reference_field_append(Mc2vrReferenceField *self, const char *icon, const char *tooltip);

G_END_DECLS

// Opens the picker of a Reference / References field's target, transient for `owner`'s window;
// `done` gets the picked value in the field's storage form; a refused pick goes out through
// `message`. Returns the picker window (closed by the caller when the owner goes away).
GtkWidget *mc2vr_reference_pick(GtkWidget *owner, const mc2vr::editor::Document *doc, const mc2vr::editor::Field &field,
                                std::function<void(const std::string &value)> done,
                                std::function<void(const std::string &message)> message);
