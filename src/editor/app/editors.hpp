// The per-kind editors (docs/editor.md "Widgets"): Mc2vrAssetEditor subclasses composing the
// components, and the registry asset kind -> editor type.
//   Mc2vrGenericEditor (derivable)      properties only: the fallback, every kind opens
//     Mc2vrTemplateEditor               + a note (rows read-only): template, template_fragment
//   Mc2vrModelEditor (derivable)        viewport | records + properties: model
//     Mc2vrModelFragmentEditor          + the preview-host picker: model_fragment
//   Mc2vrRigidModelEditor               viewport | properties: rigid_model
// script uses the generic editor.
#pragma once

#include <gtk/gtk.h>

#include "editor/app/asset_editor.hpp"
#include "editor/model/registry.hpp"

G_BEGIN_DECLS

#define MC2VR_TYPE_GENERIC_EDITOR (mc2vr_generic_editor_get_type())
G_DECLARE_DERIVABLE_TYPE(Mc2vrGenericEditor, mc2vr_generic_editor, MC2VR, GENERIC_EDITOR, Mc2vrAssetEditor)
struct _Mc2vrGenericEditorClass {
    Mc2vrAssetEditorClass parent_class;
    const char *note;   // shown above the properties (null: none)
    gpointer padding[4];
};

#define MC2VR_TYPE_TEMPLATE_EDITOR (mc2vr_template_editor_get_type())
G_DECLARE_FINAL_TYPE(Mc2vrTemplateEditor, mc2vr_template_editor, MC2VR, TEMPLATE_EDITOR, Mc2vrGenericEditor)

#define MC2VR_TYPE_MODEL_EDITOR (mc2vr_model_editor_get_type())
G_DECLARE_DERIVABLE_TYPE(Mc2vrModelEditor, mc2vr_model_editor, MC2VR, MODEL_EDITOR, Mc2vrAssetEditor)
struct _Mc2vrModelEditorClass {
    Mc2vrAssetEditorClass parent_class;
    gpointer padding[4];
};
// The side column (records, properties): subclasses add their tools to it in build.
GtkBox *mc2vr_model_editor_get_side(Mc2vrModelEditor *self);

#define MC2VR_TYPE_MODEL_FRAGMENT_EDITOR (mc2vr_model_fragment_editor_get_type())
G_DECLARE_FINAL_TYPE(Mc2vrModelFragmentEditor, mc2vr_model_fragment_editor, MC2VR, MODEL_FRAGMENT_EDITOR, Mc2vrModelEditor)

#define MC2VR_TYPE_RIGID_MODEL_EDITOR (mc2vr_rigid_model_editor_get_type())
G_DECLARE_FINAL_TYPE(Mc2vrRigidModelEditor, mc2vr_rigid_model_editor, MC2VR, RIGID_MODEL_EDITOR, Mc2vrAssetEditor)

G_END_DECLS

namespace mc2vr::editor {

// asset kind -> editor GType (the factory: mc2vr_asset_editor_new(type, doc)); fallback generic.
const EditorRegistry<GType> &editor_registry();

}  // namespace mc2vr::editor
