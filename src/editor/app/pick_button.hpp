// Mc2vrPickButton (docs/editor.md "References"): a linked button group in the look of the other
// value controls: the main button (the value and an edit icon: what is chosen; a click asks for a
// new choice, or opens the popover set), Clear (×) and Open (↗) joined on its right only where they apply (no
// insensitive buttons in the group), and any extra buttons appended to the group (a list row's
// up / down / remove). Not choosable (a locked value): no group, the dim label of the other
// disabled fields and a flat ↗ where there is something to open. The owner decides what a click does.
//   signals "choose", "clear", "open"
#pragma once

#include <gtk/gtk.h>

G_BEGIN_DECLS

#define MC2VR_TYPE_PICK_BUTTON (mc2vr_pick_button_get_type())
G_DECLARE_FINAL_TYPE(Mc2vrPickButton, mc2vr_pick_button, MC2VR, PICK_BUTTON, GtkWidget)

GtkWidget *mc2vr_pick_button_new(void);
// The shown value: the name with the hash dimmed after it (either may be empty), or None (italic,
// dim): the one look of every pick button's value.
void mc2vr_pick_button_set_value(Mc2vrPickButton *self, const char *name, const char *hash, gboolean none);
// The group (choosable) or the locked label; the tooltip (a locked value's: why).
void mc2vr_pick_button_set_choosable(Mc2vrPickButton *self, gboolean choosable, const char *tooltip);
// Clear / Open: shown where they apply.
void mc2vr_pick_button_set_clear(Mc2vrPickButton *self, gboolean available);
void mc2vr_pick_button_set_open(Mc2vrPickButton *self, gboolean available, const char *tooltip);
// A popover the main button opens instead of emitting "choose" (a list editor, a checklist);
// owned by the pick button.
void mc2vr_pick_button_set_popover(Mc2vrPickButton *self, GtkWidget *popover);
void mc2vr_pick_button_popdown(Mc2vrPickButton *self);
// Appends an icon button to the group (after Clear and Open; `tooltip` also its accessible
// label); returns it.
GtkWidget *mc2vr_pick_button_append(Mc2vrPickButton *self, const char *icon, const char *tooltip);

G_END_DECLS
