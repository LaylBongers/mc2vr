// The editor's modal dialogs (docs/editor.md "Widgets"): the pickers (asset, node, list), the Name
// dialog and the New asset dialog are GtkWindow subclasses laid out by one helper: `content` above
// a button row Cancel | OK (the theme's suggested-action, the window's default widget: Enter in an
// entry that activates the default, or on the button, chooses), Escape or Cancel closes the window
// (a cancel: nothing is chosen). `present` shows one transient for an owner's window (the editor
// window, or the dialog that opened it).
#pragma once

#include <gtk/gtk.h>

namespace mc2vr::editor::modal {

// Lays out `window` as a modal dialog titled `title`; `on_ok(window)` runs on the OK button
// (labelled `ok_label`) and on Enter. Returns the OK button.
GtkWidget *setup(GtkWindow *window, const char *title, GtkWidget *content, const char *ok_label,
                 void (*on_ok)(GtkWindow *));
// Shows `window` transient for `owner`'s window (`owner` a widget in it, or the window).
void present(GtkWindow *window, GtkWidget *owner);

}  // namespace mc2vr::editor::modal
