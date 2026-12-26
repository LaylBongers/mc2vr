// The reusable components editors compose (docs/editor.md "Widgets"), each a GtkWidget subclass
// over one Document:
//   Mc2vrViewport        the 3D view (GtkGLArea + Renderer + orbit camera) and a status line
//   Mc2vrPropertiesPanel the resolved properties with provenance; the layer's leaves editable
//   Mc2vrRecordList      the layer's records (new nodes) with numeric offset / rotation editing
//   Mc2vrHostPicker      a fragment's preview host (one of its includers)
// Each emits "message" (string: a status text, e.g. a refused edit). Edits go to the Document;
// what they change comes back through the Project's notifications as the editor's refresh, which
// calls the components' _refresh. GTK4 C API.
#pragma once

#include <gtk/gtk.h>

#include "editor/model/project.hpp"

G_BEGIN_DECLS

#define MC2VR_TYPE_VIEWPORT (mc2vr_viewport_get_type())
G_DECLARE_FINAL_TYPE(Mc2vrViewport, mc2vr_viewport, MC2VR, VIEWPORT, GtkWidget)
// Signal "frame-rendered" (int width, int height): after each frame is drawn, the GL context
// current and the frame still bound (a screenshot reads it then).
GtkWidget *mc2vr_viewport_new(mc2vr::editor::Document *doc);
void mc2vr_viewport_refresh(Mc2vrViewport *self);   // the document's view changed
void mc2vr_viewport_frame(Mc2vrViewport *self);     // frame the model
const char *mc2vr_viewport_get_status(Mc2vrViewport *self);

#define MC2VR_TYPE_PROPERTIES_PANEL (mc2vr_properties_panel_get_type())
G_DECLARE_FINAL_TYPE(Mc2vrPropertiesPanel, mc2vr_properties_panel, MC2VR, PROPERTIES_PANEL, GtkWidget)
GtkWidget *mc2vr_properties_panel_new(mc2vr::editor::Document *doc);
// Rebuilds the rows; `now` = FALSE coalesces a burst of changes (a spin drag) into one rebuild.
void mc2vr_properties_panel_refresh(Mc2vrPropertiesPanel *self, gboolean now);

#define MC2VR_TYPE_RECORD_LIST (mc2vr_record_list_get_type())
G_DECLARE_FINAL_TYPE(Mc2vrRecordList, mc2vr_record_list, MC2VR, RECORD_LIST, GtkWidget)
GtkWidget *mc2vr_record_list_new(mc2vr::editor::Document *doc);
void mc2vr_record_list_refresh(Mc2vrRecordList *self);

#define MC2VR_TYPE_HOST_PICKER (mc2vr_host_picker_get_type())
G_DECLARE_FINAL_TYPE(Mc2vrHostPicker, mc2vr_host_picker, MC2VR, HOST_PICKER, GtkWidget)
GtkWidget *mc2vr_host_picker_new(mc2vr::editor::Document *doc);
void mc2vr_host_picker_refresh(Mc2vrHostPicker *self);

G_END_DECLS
