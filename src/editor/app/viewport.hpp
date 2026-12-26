// Mc2vrViewport (docs/editor.md "Widgets"): a component (Mc2vrComponent) drawing a Document's view
// in 3D: a GtkGLArea with the Renderer and an orbit camera, a status line. Refresh takes the
// document's view (built lazily: only while mapped); a selection only redraws.
//   signal "frame-rendered" (int width, int height): after each frame is drawn, the GL context
//          current and the frame still bound (a screenshot reads it then)
#pragma once

#include <gtk/gtk.h>

#include "editor/model/project.hpp"

G_BEGIN_DECLS

#define MC2VR_TYPE_VIEWPORT (mc2vr_viewport_get_type())
G_DECLARE_FINAL_TYPE(Mc2vrViewport, mc2vr_viewport, MC2VR, VIEWPORT, GtkWidget)

GtkWidget *mc2vr_viewport_new(mc2vr::editor::Document *doc);
void mc2vr_viewport_frame(Mc2vrViewport *self);   // frame the model
const char *mc2vr_viewport_get_status(Mc2vrViewport *self);

G_END_DECLS
