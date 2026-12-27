// Mc2vrValueEditor (docs/editor.md "Field types"): one Field's value as the widget of its type:
// a spin button (Int, Float), a check button (Bool), an unquoted entry (String, List:
// comma-separated), an Mc2vrReferenceField (Reference, Name), an Mc2vrReferenceList (References),
// a drop-down (Enum, Choice), a flag checklist
// in a popover (Flags), a grid of spin buttons (Vector), or the inline TOML entry (Text: no known
// type). A field that isn't editable shows disabled (insensitive; text as a dim label), its
// tooltip saying why. An edit goes out as "edited" with the new value (typed; the Text type's
// inline TOML parsed here): at once for a
// check, a choice, a flag or Enter in an entry; a spin change once it ends (pointer release,
// focus leaving, 400 ms after the last change, unmap or _commit), each step of it going out as
// "previewing" first. Setting a field of the same type and editability updates the widgets in
// place (typing in progress and a pending spin change kept).
//   signals "edited" (pointer: const Value *, the new value), "open-asset" (string: a Reference's document id), "previewing" (pointer: const std::vector<double> *, the
//   spin values of a change in progress), "message" (string: a refused input)
#pragma once

#include <gtk/gtk.h>

#include "editor/model/project.hpp"

G_BEGIN_DECLS

#define MC2VR_TYPE_VALUE_EDITOR (mc2vr_value_editor_get_type())
G_DECLARE_FINAL_TYPE(Mc2vrValueEditor, mc2vr_value_editor, MC2VR, VALUE_EDITOR, GtkWidget)

// `doc` makes the value of a picked reference or a typed name (Mc2vrReferenceField).
GtkWidget *mc2vr_value_editor_new(const mc2vr::editor::Document *doc);
void mc2vr_value_editor_set_field(Mc2vrValueEditor *self, const mc2vr::editor::Field &field);
// Sends a pending spin change now.
void mc2vr_value_editor_commit(Mc2vrValueEditor *self);
// The last "edited" was refused: an entry keeps the typing (to fix it; leaving drops it), the
// other widgets show the field's value again.
void mc2vr_value_editor_refused(Mc2vrValueEditor *self);

G_END_DECLS
