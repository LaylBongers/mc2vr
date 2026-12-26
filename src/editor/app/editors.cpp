#include "editor/app/editors.hpp"

#include "editor/app/components.hpp"
#include "editor/app/gobject_util.hpp"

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

struct Mc2vrGenericEditorPrivate {
    GtkWidget *properties;
};

G_DEFINE_TYPE_WITH_PRIVATE(Mc2vrGenericEditor, mc2vr_generic_editor, MC2VR_TYPE_ASSET_EDITOR)

static Mc2vrGenericEditorPrivate *generic_priv(Mc2vrAssetEditor *self)
{
    return static_cast<Mc2vrGenericEditorPrivate *>(mc2vr_generic_editor_get_instance_private(MC2VR_GENERIC_EDITOR(self)));
}

static void generic_build(Mc2vrAssetEditor *self)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_start(box, 10);
    gtk_widget_set_margin_end(box, 10);
    gtk_widget_set_margin_top(box, 8);
    Document *doc = mc2vr_asset_editor_get_document(self);
    gtk_box_append(GTK_BOX(box), g::label(doc->file() + " (" + doc->kind() + ")", "title-4"));
    if (const char *note = MC2VR_GENERIC_EDITOR_GET_CLASS(self)->note) {
        GtkWidget *n = g::label(note, "dim");
        gtk_label_set_wrap(GTK_LABEL(n), TRUE);
        gtk_box_append(GTK_BOX(box), n);
    }
    generic_priv(self)->properties = properties_for(self);
    gtk_box_append(GTK_BOX(box), generic_priv(self)->properties);
    mc2vr_asset_editor_set_content(self, box);
}

static void generic_refresh(Mc2vrAssetEditor *self)
{
    mc2vr_properties_panel_refresh(MC2VR_PROPERTIES_PANEL(generic_priv(self)->properties), FALSE);
}

static void mc2vr_generic_editor_init(Mc2vrGenericEditor *) {}

static void mc2vr_generic_editor_class_init(Mc2vrGenericEditorClass *klass)
{
    MC2VR_ASSET_EDITOR_CLASS(klass)->build = generic_build;
    MC2VR_ASSET_EDITOR_CLASS(klass)->refresh = generic_refresh;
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
    GtkWidget *viewport, *records, *properties, *side;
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
    p->viewport = mc2vr_viewport_new(doc);
    mc2vr_asset_editor_set_viewport(self, p->viewport);
    p->side = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    p->records = mc2vr_record_list_new(doc);
    mc2vr_asset_editor_add_component(self, p->records);
    gtk_box_append(GTK_BOX(p->side), p->records);
    p->properties = properties_for(self);
    gtk_box_append(GTK_BOX(p->side), p->properties);
    mc2vr_asset_editor_set_content(self, split(p->viewport, p->side));
}

static void model_refresh(Mc2vrAssetEditor *self)
{
    Mc2vrModelEditorPrivate *p = model_priv(self);
    mc2vr_viewport_refresh(MC2VR_VIEWPORT(p->viewport));
    mc2vr_record_list_refresh(MC2VR_RECORD_LIST(p->records));
    mc2vr_properties_panel_refresh(MC2VR_PROPERTIES_PANEL(p->properties), FALSE);
}

// the selection / a preview: the viewport redraws, the record list follows the selection
static void model_view_changed(Mc2vrAssetEditor *self)
{
    MC2VR_ASSET_EDITOR_CLASS(mc2vr_model_editor_parent_class)->view_changed(self);
    mc2vr_record_list_refresh(MC2VR_RECORD_LIST(model_priv(self)->records));
}

static void mc2vr_model_editor_init(Mc2vrModelEditor *) {}

static void mc2vr_model_editor_class_init(Mc2vrModelEditorClass *klass)
{
    MC2VR_ASSET_EDITOR_CLASS(klass)->build = model_build;
    MC2VR_ASSET_EDITOR_CLASS(klass)->refresh = model_refresh;
    MC2VR_ASSET_EDITOR_CLASS(klass)->view_changed = model_view_changed;
}

GtkBox *mc2vr_model_editor_get_side(Mc2vrModelEditor *self)
{
    return GTK_BOX(model_priv(MC2VR_ASSET_EDITOR(self))->side);
}

// ==== Mc2vrModelFragmentEditor ==================================================================

struct _Mc2vrModelFragmentEditor {
    Mc2vrModelEditor parent_instance;
    GtkWidget *host;
};

G_DEFINE_FINAL_TYPE(Mc2vrModelFragmentEditor, mc2vr_model_fragment_editor, MC2VR_TYPE_MODEL_EDITOR)

static void fragment_build(Mc2vrAssetEditor *self)
{
    MC2VR_ASSET_EDITOR_CLASS(mc2vr_model_fragment_editor_parent_class)->build(self);
    auto *fe = MC2VR_MODEL_FRAGMENT_EDITOR(self);
    fe->host = mc2vr_host_picker_new(mc2vr_asset_editor_get_document(self));
    mc2vr_asset_editor_add_component(self, fe->host);
    gtk_box_prepend(mc2vr_model_editor_get_side(MC2VR_MODEL_EDITOR(self)), fe->host);
}

static void fragment_refresh(Mc2vrAssetEditor *self)
{
    MC2VR_ASSET_EDITOR_CLASS(mc2vr_model_fragment_editor_parent_class)->refresh(self);
    mc2vr_host_picker_refresh(MC2VR_HOST_PICKER(MC2VR_MODEL_FRAGMENT_EDITOR(self)->host));
}

static void mc2vr_model_fragment_editor_init(Mc2vrModelFragmentEditor *) {}

static void mc2vr_model_fragment_editor_class_init(Mc2vrModelFragmentEditorClass *klass)
{
    MC2VR_ASSET_EDITOR_CLASS(klass)->build = fragment_build;
    MC2VR_ASSET_EDITOR_CLASS(klass)->refresh = fragment_refresh;
}

// ==== Mc2vrRigidModelEditor =====================================================================

struct _Mc2vrRigidModelEditor {
    Mc2vrAssetEditor parent_instance;
    GtkWidget *viewport, *properties;
};

G_DEFINE_FINAL_TYPE(Mc2vrRigidModelEditor, mc2vr_rigid_model_editor, MC2VR_TYPE_ASSET_EDITOR)

static void rigid_build(Mc2vrAssetEditor *self)
{
    auto *re = MC2VR_RIGID_MODEL_EDITOR(self);
    re->viewport = mc2vr_viewport_new(mc2vr_asset_editor_get_document(self));
    mc2vr_asset_editor_set_viewport(self, re->viewport);
    re->properties = properties_for(self);
    GtkWidget *side = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_box_append(GTK_BOX(side), re->properties);
    mc2vr_asset_editor_set_content(self, split(re->viewport, side));
}

static void rigid_refresh(Mc2vrAssetEditor *self)
{
    auto *re = MC2VR_RIGID_MODEL_EDITOR(self);
    mc2vr_viewport_refresh(MC2VR_VIEWPORT(re->viewport));
    mc2vr_properties_panel_refresh(MC2VR_PROPERTIES_PANEL(re->properties), FALSE);
}

static void mc2vr_rigid_model_editor_init(Mc2vrRigidModelEditor *) {}

static void mc2vr_rigid_model_editor_class_init(Mc2vrRigidModelEditorClass *klass)
{
    MC2VR_ASSET_EDITOR_CLASS(klass)->build = rigid_build;
    MC2VR_ASSET_EDITOR_CLASS(klass)->refresh = rigid_refresh;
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
