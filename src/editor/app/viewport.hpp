// Mc2vrViewport (docs/editor.md "Widgets", "Viewport"): a component (Mc2vrComponent) drawing a
// Document's view in 3D: a GtkGLArea with the Renderer and an orbit camera, an overlay toolbar
// (the gizmo's mode and space as exclusive linked toggle groups and the textures toggle top left,
// Frame top right), a status line. Refresh takes the document's view (built lazily: only while mapped); a selection or
// a preview only redraws. A click selects the node under it (model/pick); the selected editable
// hardpoint gets the transform gizmo (model/gizmo): its drag previews (Document::preview_hardpoint) and
// commits once on release (Document::set_hardpoint). A click on a shown attachment selects its
// hardpoint.
//   props  "gizmo-mode" (string: "translate" / "rotate"), "gizmo-space" (string: "model" / "local"),
//          "textured" (boolean: the materials' textures, else grey)
//   actions viewport.gizmo-mode (W / E), viewport.gizmo-space, viewport.toggle-space (X),
//          viewport.textured (T), viewport.frame (F)
//   signal "frame-rendered" (int width, int height): after each frame is drawn, the GL context
//          current and the frame still bound (a screenshot reads it then)
#pragma once

#include <gtk/gtk.h>

#include "editor/model/project.hpp"

G_BEGIN_DECLS

#define MC2VR_TYPE_VIEWPORT (mc2vr_viewport_get_type())
G_DECLARE_FINAL_TYPE(Mc2vrViewport, mc2vr_viewport, MC2VR, VIEWPORT, GtkWidget)

GtkWidget *mc2vr_viewport_new(mc2vr::editor::Document *doc);
// Frames the selection; again (or with none) the model.
void mc2vr_viewport_frame(Mc2vrViewport *self);
const char *mc2vr_viewport_get_status(Mc2vrViewport *self);

G_END_DECLS
