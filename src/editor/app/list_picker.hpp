// Mc2vrListPicker (docs/editor.md "References"): a modal window choosing one string of a list
// (a parent's component for `remove`), with a filter; Cancel / Choose (or a double-click).
//   signals "picked" (string)
#pragma once

#include <gtk/gtk.h>

#include <string>
#include <vector>

G_BEGIN_DECLS

#define MC2VR_TYPE_LIST_PICKER (mc2vr_list_picker_get_type())
G_DECLARE_FINAL_TYPE(Mc2vrListPicker, mc2vr_list_picker, MC2VR, LIST_PICKER, GtkWindow)

GtkWidget *mc2vr_list_picker_new(const std::vector<std::string> &items, const char *title);

G_END_DECLS
