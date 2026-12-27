// Mc2vrAnimationPanel (docs/editor.md "Animation editor"): a component (Mc2vrComponent) over an
// animation Document: the clip's facts (class, frames, fps, duration, tracks and how many bind to
// the model shown, the root-motion track), the model it is shown on (a pick button opening the
// model picker: Document::set_skeleton), playback (play / pause, loop, a scrubber with the frame and
// time: Document::set_time, driven by the frame clock while playing) and the seat preview (a
// vehicle template picked from the vehicles, one of its seats, the seat's rider clips as links:
// Document::set_seat, Project::vehicle_seats).
//   props   "playing" (boolean), "loop" (boolean), "root-motion" (boolean: Document::set_root_motion)
//   actions animation.play (Space: toggles "playing"), animation.loop, animation.root-motion
#pragma once

#include <gtk/gtk.h>

#include "editor/model/project.hpp"

G_BEGIN_DECLS

#define MC2VR_TYPE_ANIMATION_PANEL (mc2vr_animation_panel_get_type())
G_DECLARE_FINAL_TYPE(Mc2vrAnimationPanel, mc2vr_animation_panel, MC2VR, ANIMATION_PANEL, GtkWidget)

GtkWidget *mc2vr_animation_panel_new(mc2vr::editor::Document *doc);

G_END_DECLS
