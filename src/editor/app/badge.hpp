// The source badge (docs/editor.md "Widgets"): a label naming where a value comes from (the short
// provenance, model badge_text) coloured by its origin, the full source in its tooltip. One look
// for the outline rows, the inspector headers, the field list and the Raw view.
#pragma once

#include <gtk/gtk.h>

#include <string>

#include "editor/model/project.hpp"

// The style class colouring a label by origin ("origin-this", ...: the window's CSS, theme colours).
const char *mc2vr_origin_class(mc2vr::editor::Origin origin);
// A badge label, empty until set.
GtkWidget *mc2vr_badge_new(void);
void mc2vr_badge_set(GtkWidget *badge, mc2vr::editor::Origin origin, const std::string &source);
