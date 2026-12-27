#include "editor/app/editors.hpp"

#include <map>

#include "editor/app/field_inspector.hpp"
#include "editor/app/gobject_util.hpp"
#include "editor/app/node_inspector.hpp"
#include "editor/app/outline.hpp"
#include "editor/app/viewport.hpp"

using namespace mc2vr::editor;
namespace g = mc2vr::editor::gobj;

namespace {

constexpr int LEFT_WIDTH = 300, RIGHT_WIDTH = 376;   // the right one holds its padding

// A side column; `padded`: the panel padding around it (else its content pads itself, so a
// divider inside it runs edge to edge)
GtkWidget *column(int width, bool padded)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    if (padded)
        g::set_margins(box, 8, 6, 6);
    gtk_widget_set_size_request(box, width, -1);
    return box;
}

// a | b, the side that isn't `grow` keeping its width when the window resizes
GtkWidget *paned(GtkWidget *a, GtkWidget *b, bool grow_start)
{
    GtkWidget *p = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_paned_set_start_child(GTK_PANED(p), a);
    gtk_paned_set_end_child(GTK_PANED(p), b);
    gtk_paned_set_resize_start_child(GTK_PANED(p), grow_start);
    gtk_paned_set_resize_end_child(GTK_PANED(p), !grow_start);
    gtk_paned_set_shrink_start_child(GTK_PANED(p), FALSE);
    gtk_paned_set_shrink_end_child(GTK_PANED(p), FALSE);
    return p;
}

GtkWidget *component(Mc2vrAssetEditor *self, GtkWidget *c)
{
    gtk_widget_set_vexpand(c, TRUE);
    mc2vr_asset_editor_add_component(self, c);
    return c;
}

// An outline and its inspector (the inspected key bound to the selection).
struct Page {
    const char *title;
    GtkWidget *outline, *inspector;
};

Page page(Mc2vrAssetEditor *self, const char *title, GtkWidget *outline, GtkWidget *inspector)
{
    component(self, outline);
    component(self, inspector);
    g_object_bind_property(outline, "selected", inspector, "key", G_BINDING_SYNC_CREATE);
    return {title, outline, inspector};
}

Page materials_page(Mc2vrAssetEditor *self, Document *doc)
{
    return page(self, "Materials",
                mc2vr_outline_new(doc, [](const Document &d) { return outline_of(d.model_materials()); }, "Filter materials", FALSE),
                mc2vr_field_inspector_new(doc, [](const Document &d, const std::string &key) {
                    return inspect(d.model_materials(), key);
                }, "Select a material"));
}

// the file's own keys (Document::file_fields): the left-most tab of every editor with tabs
Page file_page(Mc2vrAssetEditor *self, Document *doc)
{
    return page(self, "File", mc2vr_outline_new(doc, [](const Document &d) { return outline_of_file(d); }, "Filter", FALSE),
                mc2vr_field_inspector_new(doc, inspect_file, "No file keys"));
}

// The editor's layout: left the pages' outlines as notebook tabs (parallel panes of one editor,
// as the document tabs; `shown` selected), right a stack of their inspectors following the shown
// tab, the viewport (if any) between them.
void tabbed_content(Mc2vrAssetEditor *self, std::initializer_list<Page> pages, int shown, GtkWidget *viewport,
                    int left_width)
{
    GtkWidget *tabs = gtk_notebook_new();
    GtkWidget *inspectors = gtk_stack_new();
    for (const Page &p : pages) {
        GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        gtk_widget_set_margin_top(box, 6);
        gtk_box_append(GTK_BOX(box), p.outline);
        gtk_stack_add_named(GTK_STACK(inspectors), p.inspector, p.title);
        g_object_set_data(G_OBJECT(box), "inspector", p.inspector);
        gtk_notebook_append_page(GTK_NOTEBOOK(tabs), box, gtk_label_new(p.title));
    }
    gtk_notebook_set_current_page(GTK_NOTEBOOK(tabs), shown);
    gtk_stack_set_visible_child(GTK_STACK(inspectors), pages.begin()[shown].inspector);
    g_signal_connect_object(tabs, "switch-page", G_CALLBACK(+[](GtkNotebook *, GtkWidget *box, guint, GtkStack *inspectors) {
        gtk_stack_set_visible_child(inspectors, GTK_WIDGET(g_object_get_data(G_OBJECT(box), "inspector")));
    }), inspectors, G_CONNECT_DEFAULT);
    GtkWidget *left = column(left_width, true);
    gtk_widget_set_vexpand(tabs, TRUE);
    gtk_box_append(GTK_BOX(left), tabs);
    GtkWidget *right = column(RIGHT_WIDTH, false);   // the inspectors pad themselves
    gtk_widget_set_vexpand(inspectors, TRUE);
    gtk_box_append(GTK_BOX(right), inspectors);
    mc2vr_asset_editor_set_content(self, paned(left, viewport ? paned(viewport, right, true) : right, false));
}

}  // namespace

// ==== Mc2vrGenericEditor ========================================================================
// No content of its own: the base shows the Raw view alone.

G_DEFINE_TYPE(Mc2vrGenericEditor, mc2vr_generic_editor, MC2VR_TYPE_ASSET_EDITOR)

static void mc2vr_generic_editor_init(Mc2vrGenericEditor *) {}

static void mc2vr_generic_editor_class_init(Mc2vrGenericEditorClass *) {}

// ==== Mc2vrTemplateEditor =======================================================================

struct _Mc2vrTemplateEditor {
    Mc2vrAssetEditor parent_instance;
};

G_DEFINE_FINAL_TYPE(Mc2vrTemplateEditor, mc2vr_template_editor, MC2VR_TYPE_ASSET_EDITOR)

// File | Components tabs | the inspector
static void template_build(Mc2vrAssetEditor *self)
{
    Document *doc = mc2vr_asset_editor_get_document(self);
    Page components = page(self, "Components",
                           mc2vr_outline_new(doc, [](const Document &d) { return outline_of(d.template_components()); },
                                             "Filter components", FALSE),
                           mc2vr_field_inspector_new(doc, [](const Document &d, const std::string &key) {
                               return inspect(d.template_components(), key);
                           }, "Select a component"));
    tabbed_content(self, {file_page(self, doc), components}, 1, nullptr, LEFT_WIDTH + 60);
}

static void mc2vr_template_editor_init(Mc2vrTemplateEditor *) {}

static void mc2vr_template_editor_class_init(Mc2vrTemplateEditorClass *klass)
{
    MC2VR_ASSET_EDITOR_CLASS(klass)->build = template_build;
}

// ==== Mc2vrModelEditor ==========================================================================

struct _Mc2vrModelEditor {
    Mc2vrAssetEditor parent_instance;
};

G_DEFINE_FINAL_TYPE(Mc2vrModelEditor, mc2vr_model_editor, MC2VR_TYPE_ASSET_EDITOR)

// File | Nodes | Materials tabs | the viewport | the inspector (the node inspector follows the
// document's selected node, as the node tree and the viewport; it lists the items docking on it)
static void model_build(Mc2vrAssetEditor *self)
{
    Document *doc = mc2vr_asset_editor_get_document(self);
    GtkWidget *viewport = mc2vr_viewport_new(doc);
    mc2vr_asset_editor_set_viewport(self, viewport);
    GtkWidget *nodes = component(self, mc2vr_outline_new(doc, outline_of_nodes, "Filter nodes", TRUE));
    Page node_page{"Nodes", nodes, component(self, mc2vr_node_inspector_new(doc))};
    tabbed_content(self, {file_page(self, doc), node_page, materials_page(self, doc)}, 1, viewport, LEFT_WIDTH);
}

static void mc2vr_model_editor_init(Mc2vrModelEditor *) {}

static void mc2vr_model_editor_class_init(Mc2vrModelEditorClass *klass)
{
    MC2VR_ASSET_EDITOR_CLASS(klass)->build = model_build;
}

// ==== Mc2vrRigidModelEditor =====================================================================

struct _Mc2vrRigidModelEditor {
    Mc2vrAssetEditor parent_instance;
};

G_DEFINE_FINAL_TYPE(Mc2vrRigidModelEditor, mc2vr_rigid_model_editor, MC2VR_TYPE_ASSET_EDITOR)

// File | Materials tabs | the viewport | the inspector (a rigid model's one node needs no tree)
static void rigid_build(Mc2vrAssetEditor *self)
{
    Document *doc = mc2vr_asset_editor_get_document(self);
    GtkWidget *viewport = mc2vr_viewport_new(doc);
    mc2vr_asset_editor_set_viewport(self, viewport);
    tabbed_content(self, {file_page(self, doc), materials_page(self, doc)}, 1, viewport, LEFT_WIDTH);
}

static void mc2vr_rigid_model_editor_init(Mc2vrRigidModelEditor *) {}

static void mc2vr_rigid_model_editor_class_init(Mc2vrRigidModelEditorClass *klass)
{
    MC2VR_ASSET_EDITOR_CLASS(klass)->build = rigid_build;
}

// ==== editor types ==============================================================================

namespace mc2vr::editor {

GType editor_type(const std::string &kind)
{
    static const std::map<std::string, GType> types = {
        {"model", MC2VR_TYPE_MODEL_EDITOR},
        {"model_fragment", MC2VR_TYPE_MODEL_EDITOR},
        {"rigid_model", MC2VR_TYPE_RIGID_MODEL_EDITOR},
        {"template", MC2VR_TYPE_TEMPLATE_EDITOR},
        {"template_fragment", MC2VR_TYPE_TEMPLATE_EDITOR},
    };
    auto it = types.find(kind);
    return it != types.end() ? it->second : MC2VR_TYPE_GENERIC_EDITOR;
}

}  // namespace mc2vr::editor
