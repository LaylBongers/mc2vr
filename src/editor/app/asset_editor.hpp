// Mc2vrAssetEditor (docs/editor.md "Widgets"): the derivable base of the per-kind editors, one per
// tab, over one Document (an open asset file).
//   properties  "document" (pointer, construct-only), "file", "kind" (strings, read-only),
//               "title" (the tab label: the file name, "*" when dirty, " (stock)" for a
//               read-only stock document), "dirty" (boolean), "show-raw" (boolean: the Raw
//               view instead of the editor's content; the toolbar's Raw toggle)
//   signals     "message" (string: a status text from the editor or its components),
//               "open-asset" (string file: a file to open in a tab, e.g. the override just created)
//   vfuncs      build (construct the UI: called once, with the document set), refresh (what
//               changed since the last refresh, Mc2vrChange flags; default: hand it to every
//               registered component, Mc2vrComponent), save, revert, frame (default: frame the
//               viewport set with _set_viewport)
//   actions     editor.save, editor.revert (asks first), editor.undo, editor.redo, editor.frame,
//               editor.override, editor.show-raw (the property): enabled per editor (save / revert while dirty, undo / redo from
//               the layer's history, frame only with a viewport, override only for a stock
//               document: Document::create_override, then "open-asset"); the editor's toolbar
//               shows them (a stock document's: a read-only note and Create override)
// The window calls _changed on the Project's notifications. Changes are coalesced into one
// refresh (on idle; the flags or-ed), and only while the editor is mapped: a hidden tab catches up
// when it is shown. "title" / "dirty" and the actions update at once.
#pragma once

#include <gtk/gtk.h>

#include "editor/app/component.hpp"
#include "editor/model/project.hpp"

G_BEGIN_DECLS

#define MC2VR_TYPE_ASSET_EDITOR (mc2vr_asset_editor_get_type())
G_DECLARE_DERIVABLE_TYPE(Mc2vrAssetEditor, mc2vr_asset_editor, MC2VR, ASSET_EDITOR, GtkWidget)

struct _Mc2vrAssetEditorClass {
    GtkWidgetClass parent_class;
    void (*build)(Mc2vrAssetEditor *self);
    void (*refresh)(Mc2vrAssetEditor *self, Mc2vrChange change);
    gboolean (*save)(Mc2vrAssetEditor *self, GError **error);
    void (*revert)(Mc2vrAssetEditor *self);
    void (*frame)(Mc2vrAssetEditor *self);
    gpointer padding[8];
};

// The editor of `type` (a subclass) over `doc`.
GtkWidget *mc2vr_asset_editor_new(GType type, mc2vr::editor::Document *doc);

mc2vr::editor::Document *mc2vr_asset_editor_get_document(Mc2vrAssetEditor *self);
const char *mc2vr_asset_editor_get_file(Mc2vrAssetEditor *self);
gboolean mc2vr_asset_editor_get_dirty(Mc2vrAssetEditor *self);
// The viewport, if the editor has one (null otherwise).
GtkWidget *mc2vr_asset_editor_get_viewport(Mc2vrAssetEditor *self);

// The document (or what it resolves from) changed: refresh owed.
void mc2vr_asset_editor_changed(Mc2vrAssetEditor *self, Mc2vrChange change);
gboolean mc2vr_asset_editor_save(Mc2vrAssetEditor *self, GError **error);
void mc2vr_asset_editor_revert(Mc2vrAssetEditor *self);
void mc2vr_asset_editor_frame(Mc2vrAssetEditor *self);
// Finishes the components' edits in progress (mc2vr_component_commit); saving, undo / redo do it
// first. The window calls it before asking about unsaved edits.
void mc2vr_asset_editor_commit(Mc2vrAssetEditor *self);
// Detaches the editor from its document before the document is closed: cancels its pending
// refresh, drops its components (their sources go with them) and the document; the editor then
// does nothing. The window calls it before removing the tab and Project::close.
void mc2vr_asset_editor_close(Mc2vrAssetEditor *self);

// For subclasses (in build): the editor's content (once; placed beside the Raw view, which the
// base adds to every editor: without content the Raw view is the content), and its components (Mc2vrComponent widgets:
// refreshed by the default refresh, their "message" relayed; the viewport, also a component, is
// what frame and screenshots use).
void mc2vr_asset_editor_set_content(Mc2vrAssetEditor *self, GtkWidget *content);
void mc2vr_asset_editor_add_component(Mc2vrAssetEditor *self, GtkWidget *component);
void mc2vr_asset_editor_set_viewport(Mc2vrAssetEditor *self, GtkWidget *viewport);
void mc2vr_asset_editor_message(Mc2vrAssetEditor *self, const char *text);

G_END_DECLS
