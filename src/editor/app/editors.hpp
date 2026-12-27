// The per-kind editors (docs/editor.md "Widgets"): Mc2vrAssetEditor subclasses composing the
// components, and the editor type of an asset kind. Every editor also has the Raw view (the base's
// toolbar toggle) and, for a fragment, the preview-host picker (the base's toolbar); the generic
// editor is only the Raw view.
//   Mc2vrGenericEditor (derivable)      the Raw view only: the fallback, every kind opens (script)
//   Mc2vrTemplateEditor                 File / Components | inspector: template, template_fragment
//   Mc2vrModelEditor                    File / Nodes / Materials | viewport | inspector: model,
//                                       model_fragment
//   Mc2vrRigidModelEditor               File / Nodes / Materials | viewport | inspector: rigid_model
//   Mc2vrAnimationEditor                viewport | animation panel: animation (stock clips, read-only)
#pragma once

#include <gtk/gtk.h>

#include <string>

#include "editor/app/asset_editor.hpp"

G_BEGIN_DECLS

#define MC2VR_TYPE_GENERIC_EDITOR (mc2vr_generic_editor_get_type())
G_DECLARE_DERIVABLE_TYPE(Mc2vrGenericEditor, mc2vr_generic_editor, MC2VR, GENERIC_EDITOR, Mc2vrAssetEditor)
struct _Mc2vrGenericEditorClass {
    Mc2vrAssetEditorClass parent_class;
    gpointer padding[4];
};

#define MC2VR_TYPE_TEMPLATE_EDITOR (mc2vr_template_editor_get_type())
G_DECLARE_FINAL_TYPE(Mc2vrTemplateEditor, mc2vr_template_editor, MC2VR, TEMPLATE_EDITOR, Mc2vrAssetEditor)

#define MC2VR_TYPE_MODEL_EDITOR (mc2vr_model_editor_get_type())
G_DECLARE_FINAL_TYPE(Mc2vrModelEditor, mc2vr_model_editor, MC2VR, MODEL_EDITOR, Mc2vrAssetEditor)

#define MC2VR_TYPE_RIGID_MODEL_EDITOR (mc2vr_rigid_model_editor_get_type())
G_DECLARE_FINAL_TYPE(Mc2vrRigidModelEditor, mc2vr_rigid_model_editor, MC2VR, RIGID_MODEL_EDITOR, Mc2vrAssetEditor)

#define MC2VR_TYPE_ANIMATION_EDITOR (mc2vr_animation_editor_get_type())
G_DECLARE_FINAL_TYPE(Mc2vrAnimationEditor, mc2vr_animation_editor, MC2VR, ANIMATION_EDITOR, Mc2vrAssetEditor)

G_END_DECLS

namespace mc2vr::editor {

// The editor type of an asset kind (mc2vr_asset_editor_new(type, doc)); the generic editor for a
// kind without its own.
GType editor_type(const std::string &kind);

}  // namespace mc2vr::editor
