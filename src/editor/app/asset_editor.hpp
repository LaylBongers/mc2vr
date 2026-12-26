// Mc2vrAssetEditor (docs/editor.md "Widgets"): the derivable base of the per-kind editors, one per
// tab, over one Document (an open asset file).
//   properties  "document" (pointer, construct-only), "file", "kind" (strings, read-only),
//               "title" (the tab label: the file name, "*" when dirty), "dirty" (boolean)
//   signals     "message" (string: a status text from the editor or its components)
//   vfuncs      build (construct the UI: called once, with the document set), refresh (the
//               document's resolved view changed: an edit here or in another tab), view_changed
//               (only the selection or a transform preview changed: no rebuild; default: redraw
//               the viewport), save, revert, frame (default: frame the viewport set with _set_viewport)
//   actions     editor.save, editor.revert (asks first), editor.frame: enabled per editor (save /
//               revert while dirty, frame only with a viewport); the editor's toolbar shows them
// The window calls _document_changed / _view_changed on the Project's notifications. A change
// is coalesced into one refresh (on idle), and only while the editor is mapped: a hidden tab
// catches up when it is shown. "title" / "dirty" update at once.
#pragma once

#include <gtk/gtk.h>

#include "editor/model/project.hpp"

G_BEGIN_DECLS

#define MC2VR_TYPE_ASSET_EDITOR (mc2vr_asset_editor_get_type())
G_DECLARE_DERIVABLE_TYPE(Mc2vrAssetEditor, mc2vr_asset_editor, MC2VR, ASSET_EDITOR, GtkWidget)

struct _Mc2vrAssetEditorClass {
    GtkWidgetClass parent_class;
    void (*build)(Mc2vrAssetEditor *self);
    void (*refresh)(Mc2vrAssetEditor *self);
    void (*view_changed)(Mc2vrAssetEditor *self);
    gboolean (*save)(Mc2vrAssetEditor *self, GError **error);
    void (*revert)(Mc2vrAssetEditor *self);
    void (*frame)(Mc2vrAssetEditor *self);
    gpointer padding[8];
};

// The editor of `type` (a subclass) over `doc`.
GtkWidget *mc2vr_asset_editor_new(GType type, mc2vr::editor::Document *doc);

mc2vr::editor::Document *mc2vr_asset_editor_get_document(Mc2vrAssetEditor *self);
const char *mc2vr_asset_editor_get_file(Mc2vrAssetEditor *self);
const char *mc2vr_asset_editor_get_title(Mc2vrAssetEditor *self);
gboolean mc2vr_asset_editor_get_dirty(Mc2vrAssetEditor *self);
// The viewport, if the editor has one (null otherwise).
GtkWidget *mc2vr_asset_editor_get_viewport(Mc2vrAssetEditor *self);

void mc2vr_asset_editor_document_changed(Mc2vrAssetEditor *self);
void mc2vr_asset_editor_view_changed(Mc2vrAssetEditor *self);
gboolean mc2vr_asset_editor_save(Mc2vrAssetEditor *self, GError **error);
void mc2vr_asset_editor_revert(Mc2vrAssetEditor *self);
void mc2vr_asset_editor_frame(Mc2vrAssetEditor *self);
// Detaches the editor from its document before the document is closed: cancels its pending
// refresh, drops its components (their sources go with them) and the document; the editor then
// does nothing. The window calls it before removing the tab and Project::close.
void mc2vr_asset_editor_close(Mc2vrAssetEditor *self);

// For subclasses (in build): the editor's content, and its components (their "message" is
// relayed; the viewport is what frame and screenshots use).
void mc2vr_asset_editor_set_content(Mc2vrAssetEditor *self, GtkWidget *content);
void mc2vr_asset_editor_add_component(Mc2vrAssetEditor *self, GtkWidget *component);
void mc2vr_asset_editor_set_viewport(Mc2vrAssetEditor *self, GtkWidget *viewport);
void mc2vr_asset_editor_message(Mc2vrAssetEditor *self, const char *text);

G_END_DECLS
