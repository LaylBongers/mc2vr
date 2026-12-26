#include "editor/app/editors.hpp"

#include "editor/app/gobject_util.hpp"
#include "editor/app/host_picker.hpp"
#include "editor/app/properties_panel.hpp"
#include "editor/app/record_list.hpp"
#include "editor/app/viewport.hpp"

using namespace mc2vr::editor;
namespace g = mc2vr::editor::gobj;

namespace {

// viewport | side column, the side not resized with the window
GtkWidget *split(GtkWidget *viewport, GtkWidget *side)
{
    gtk_widget_set_margin_start(side, 8);
    gtk_widget_set_margin_end(side, 8);
    gtk_widget_set_margin_top(side, 6);
    gtk_widget_set_size_request(side, 440, -1);
    GtkWidget *paned = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_paned_set_start_child(GTK_PANED(paned), viewport);
    gtk_paned_set_end_child(GTK_PANED(paned), side);
    gtk_paned_set_resize_end_child(GTK_PANED(paned), FALSE);
    gtk_paned_set_shrink_end_child(GTK_PANED(paned), FALSE);
    return paned;
}

GtkWidget *properties_for(Mc2vrAssetEditor *self)
{
    GtkWidget *p = mc2vr_properties_panel_new(mc2vr_asset_editor_get_document(self));
    gtk_widget_set_vexpand(p, TRUE);
    mc2vr_asset_editor_add_component(self, p);
    return p;
}

}  // namespace

// ==== Mc2vrGenericEditor ========================================================================

G_DEFINE_TYPE(Mc2vrGenericEditor, mc2vr_generic_editor, MC2VR_TYPE_ASSET_EDITOR)

static void generic_build(Mc2vrAssetEditor *self)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_start(box, 10);
    gtk_widget_set_margin_end(box, 10);
    gtk_widget_set_margin_top(box, 8);
    Document *doc = mc2vr_asset_editor_get_document(self);
    gtk_box_append(GTK_BOX(box), g::label(doc->file() + " (" + doc->kind() + ")", "title-4"));
    const char *note = MC2VR_GENERIC_EDITOR_GET_CLASS(self)->note;
    if (note && doc->editable()) {   // a stock document's toolbar says it's read-only
        GtkWidget *n = g::label(note, "dim");
        gtk_label_set_wrap(GTK_LABEL(n), TRUE);
        gtk_box_append(GTK_BOX(box), n);
    }
    gtk_box_append(GTK_BOX(box), properties_for(self));
    mc2vr_asset_editor_set_content(self, box);
}

static void mc2vr_generic_editor_init(Mc2vrGenericEditor *) {}

static void mc2vr_generic_editor_class_init(Mc2vrGenericEditorClass *klass)
{
    MC2VR_ASSET_EDITOR_CLASS(klass)->build = generic_build;
}

// ==== Mc2vrTemplateEditor =======================================================================

struct _Mc2vrTemplateEditor {
    Mc2vrGenericEditor parent_instance;
};

G_DEFINE_FINAL_TYPE(Mc2vrTemplateEditor, mc2vr_template_editor, MC2VR_TYPE_GENERIC_EDITOR)

static void mc2vr_template_editor_init(Mc2vrTemplateEditor *) {}

static void mc2vr_template_editor_class_init(Mc2vrTemplateEditorClass *klass)
{
    MC2VR_GENERIC_EDITOR_CLASS(klass)->note =
        "Template components resolved over the stock template database. Row arrays are read-only here "
        "(rows are set whole in the file); single fields are editable.";
}

// ==== Mc2vrModelEditor ==========================================================================

struct Mc2vrModelEditorPrivate {
    GtkWidget *side;
};

G_DEFINE_TYPE_WITH_PRIVATE(Mc2vrModelEditor, mc2vr_model_editor, MC2VR_TYPE_ASSET_EDITOR)

static Mc2vrModelEditorPrivate *model_priv(Mc2vrAssetEditor *self)
{
    return static_cast<Mc2vrModelEditorPrivate *>(mc2vr_model_editor_get_instance_private(MC2VR_MODEL_EDITOR(self)));
}

static void model_build(Mc2vrAssetEditor *self)
{
    Mc2vrModelEditorPrivate *p = model_priv(self);
    Document *doc = mc2vr_asset_editor_get_document(self);
    GtkWidget *viewport = mc2vr_viewport_new(doc);
    mc2vr_asset_editor_set_viewport(self, viewport);
    p->side = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    GtkWidget *records = mc2vr_record_list_new(doc);
    mc2vr_asset_editor_add_component(self, records);
    gtk_box_append(GTK_BOX(p->side), records);
    gtk_box_append(GTK_BOX(p->side), properties_for(self));
    mc2vr_asset_editor_set_content(self, split(viewport, p->side));
}

static void mc2vr_model_editor_init(Mc2vrModelEditor *) {}

static void mc2vr_model_editor_class_init(Mc2vrModelEditorClass *klass)
{
    MC2VR_ASSET_EDITOR_CLASS(klass)->build = model_build;
}

GtkBox *mc2vr_model_editor_get_side(Mc2vrModelEditor *self)
{
    return GTK_BOX(model_priv(MC2VR_ASSET_EDITOR(self))->side);
}

// ==== Mc2vrModelFragmentEditor ==================================================================

struct _Mc2vrModelFragmentEditor {
    Mc2vrModelEditor parent_instance;
};

G_DEFINE_FINAL_TYPE(Mc2vrModelFragmentEditor, mc2vr_model_fragment_editor, MC2VR_TYPE_MODEL_EDITOR)

static void fragment_build(Mc2vrAssetEditor *self)
{
    MC2VR_ASSET_EDITOR_CLASS(mc2vr_model_fragment_editor_parent_class)->build(self);
    GtkWidget *host = mc2vr_host_picker_new(mc2vr_asset_editor_get_document(self));
    mc2vr_asset_editor_add_component(self, host);
    gtk_box_prepend(mc2vr_model_editor_get_side(MC2VR_MODEL_EDITOR(self)), host);
}

static void mc2vr_model_fragment_editor_init(Mc2vrModelFragmentEditor *) {}

static void mc2vr_model_fragment_editor_class_init(Mc2vrModelFragmentEditorClass *klass)
{
    MC2VR_ASSET_EDITOR_CLASS(klass)->build = fragment_build;
}

// ==== Mc2vrRigidModelEditor =====================================================================

struct _Mc2vrRigidModelEditor {
    Mc2vrAssetEditor parent_instance;
};

G_DEFINE_FINAL_TYPE(Mc2vrRigidModelEditor, mc2vr_rigid_model_editor, MC2VR_TYPE_ASSET_EDITOR)

static void rigid_build(Mc2vrAssetEditor *self)
{
    GtkWidget *viewport = mc2vr_viewport_new(mc2vr_asset_editor_get_document(self));
    mc2vr_asset_editor_set_viewport(self, viewport);
    GtkWidget *side = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_box_append(GTK_BOX(side), properties_for(self));
    mc2vr_asset_editor_set_content(self, split(viewport, side));
}

static void mc2vr_rigid_model_editor_init(Mc2vrRigidModelEditor *) {}

static void mc2vr_rigid_model_editor_class_init(Mc2vrRigidModelEditorClass *klass)
{
    MC2VR_ASSET_EDITOR_CLASS(klass)->build = rigid_build;
}

// ==== registry ==================================================================================

namespace mc2vr::editor {

const EditorRegistry<GType> &editor_registry()
{
    static EditorRegistry<GType> r = [] {
        EditorRegistry<GType> r;
        r.set_fallback(MC2VR_TYPE_GENERIC_EDITOR);
        r.add("model", MC2VR_TYPE_MODEL_EDITOR);
        r.add("model_fragment", MC2VR_TYPE_MODEL_FRAGMENT_EDITOR);
        r.add("rigid_model", MC2VR_TYPE_RIGID_MODEL_EDITOR);
        r.add("template", MC2VR_TYPE_TEMPLATE_EDITOR);
        r.add("template_fragment", MC2VR_TYPE_TEMPLATE_EDITOR);
        return r;
    }();
    return r;
}

}  // namespace mc2vr::editor
