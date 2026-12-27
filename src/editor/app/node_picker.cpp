#include "editor/app/node_picker.hpp"

#include <string>
#include <vector>

#include "editor/app/gobject_util.hpp"
#include "editor/app/asset_picker.hpp"
#include "editor/app/outline.hpp"
#include "editor/app/pick_button.hpp"
#include "editor/model/browser.hpp"

using namespace mc2vr::editor;
namespace g = mc2vr::editor::gobj;

namespace {

struct NodePickerImpl {
    const Document *doc = nullptr;
    std::string model;   // whose nodes are listed
    bool fixed = false;  // the field names the model
    GtkWidget *host = nullptr, *which = nullptr, *slot = nullptr, *outline = nullptr;
    GtkWidget *dialog = nullptr;   // an open model picker (weak)
};

guint picked_signal;

const char *WHICH[] = {"All nodes", "Bones", "Hardpoints"};

}  // namespace

struct _Mc2vrNodePicker {
    GtkWindow parent_instance;
    NodePickerImpl *d;
};

G_DEFINE_FINAL_TYPE(Mc2vrNodePicker, mc2vr_node_picker, GTK_TYPE_WINDOW)

namespace {

// The node tree of the chosen model and filter (a new outline: its source is fixed).
void fill(Mc2vrNodePicker *self)
{
    NodePickerImpl &d = *self->d;
    std::string model = d.model;
    mc2vr_pick_button_set_value(MC2VR_PICK_BUTTON(d.host), model.c_str(), "", model.empty());
    auto which = FieldType::Nodes(gtk_drop_down_get_selected(GTK_DROP_DOWN(d.which)));
    if (d.outline)
        gtk_box_remove(GTK_BOX(d.slot), d.outline);
    // the outline only reads through the document (no follow, not a registered component)
    d.outline = mc2vr_outline_new(const_cast<Document *>(d.doc), [model, which](const Document &doc) {
        return outline_of(doc.nodes_of(model), which);
    }, "Filter nodes", FALSE);
    gtk_widget_set_vexpand(d.outline, TRUE);
    gtk_box_append(GTK_BOX(d.slot), d.outline);
}

void choose(Mc2vrNodePicker *self)
{
    const char *key = self->d->outline ? mc2vr_outline_get_selected(MC2VR_OUTLINE(self->d->outline)) : nullptr;
    if (!key || !*key)
        return;
    std::string node = key;
    g_signal_emit(self, picked_signal, 0, node.c_str());
    gtk_window_destroy(GTK_WINDOW(self));
}

}  // namespace

static void mc2vr_node_picker_init(Mc2vrNodePicker *self)
{
    self->d = new NodePickerImpl;
}

static void mc2vr_node_picker_dispose(GObject *obj)
{
    if (GtkWidget *dialog = MC2VR_NODE_PICKER(obj)->d->dialog)
        gtk_window_destroy(GTK_WINDOW(dialog));
    G_OBJECT_CLASS(mc2vr_node_picker_parent_class)->dispose(obj);
}

static void mc2vr_node_picker_finalize(GObject *obj)
{
    delete MC2VR_NODE_PICKER(obj)->d;
    G_OBJECT_CLASS(mc2vr_node_picker_parent_class)->finalize(obj);
}

static void mc2vr_node_picker_class_init(Mc2vrNodePickerClass *klass)
{
    G_OBJECT_CLASS(klass)->dispose = mc2vr_node_picker_dispose;
    G_OBJECT_CLASS(klass)->finalize = mc2vr_node_picker_finalize;
    picked_signal = g_signal_new("picked", MC2VR_TYPE_NODE_PICKER, G_SIGNAL_RUN_LAST, 0, nullptr, nullptr, nullptr,
                                 G_TYPE_NONE, 1, G_TYPE_STRING);
}

GtkWidget *mc2vr_node_picker_new(const Document *doc, const Field &field)
{
    auto *self = MC2VR_NODE_PICKER(g_object_new(MC2VR_TYPE_NODE_PICKER, nullptr));
    NodePickerImpl &d = *self->d;
    d.doc = doc;
    std::vector<std::string> hosts = doc->node_hosts(field);
    d.model = hosts.empty() ? std::string() : hosts.front();
    d.fixed = !field.type.model.empty();
    gtk_window_set_title(GTK_WINDOW(self), ("Choose a node: " + field.name).c_str());
    gtk_window_set_modal(GTK_WINDOW(self), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(self), 420, 600);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_start(box, 8);
    gtk_widget_set_margin_end(box, 8);
    gtk_widget_set_margin_top(box, 8);
    gtk_widget_set_margin_bottom(box, 8);
    GtkWidget *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    // the model: fixed by the field, else chosen with the asset picker (models)
    d.host = mc2vr_pick_button_new();
    gtk_widget_set_hexpand(d.host, TRUE);
    mc2vr_pick_button_set_choosable(MC2VR_PICK_BUTTON(d.host), !d.fixed, "Model");
    g_signal_connect_swapped(d.host, "choose", G_CALLBACK(+[](Mc2vrNodePicker *self) {
        NodePickerImpl &d = *self->d;
        if (d.dialog)
            gtk_window_destroy(GTK_WINDOW(d.dialog));
        d.dialog = mc2vr_asset_picker_new(d.doc->project(), {"model"}, "Choose a model");
        g_object_add_weak_pointer(G_OBJECT(d.dialog), reinterpret_cast<gpointer *>(&d.dialog));
        g_signal_connect_object(d.dialog, "picked", G_CALLBACK(+[](GtkWidget *, gpointer entry, gpointer p) {
            auto *self = MC2VR_NODE_PICKER(p);
            self->d->model = static_cast<const BrowserEntry *>(entry)->name;
            fill(self);
        }), self, G_CONNECT_DEFAULT);
        gtk_window_set_transient_for(GTK_WINDOW(d.dialog), GTK_WINDOW(self));
        gtk_window_present(GTK_WINDOW(d.dialog));
    }), self);
    d.which = gtk_drop_down_new_from_strings(WHICH);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(d.which), guint(field.type.nodes));
    gtk_box_append(GTK_BOX(top), d.host);
    gtk_box_append(GTK_BOX(top), d.which);
    gtk_box_append(GTK_BOX(box), top);
    d.slot = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_vexpand(d.slot, TRUE);
    gtk_box_append(GTK_BOX(box), d.slot);
    GtkWidget *buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_halign(buttons, GTK_ALIGN_END);
    GtkWidget *cancel = gtk_button_new_with_label("Cancel");
    g_signal_connect_swapped(cancel, "clicked", G_CALLBACK(gtk_window_destroy), self);
    GtkWidget *ok = gtk_button_new_with_label("Choose");
    gtk_widget_add_css_class(ok, "suggested-action");
    g_signal_connect_swapped(ok, "clicked", G_CALLBACK(choose), self);
    gtk_box_append(GTK_BOX(buttons), cancel);
    gtk_box_append(GTK_BOX(buttons), ok);
    gtk_box_append(GTK_BOX(box), buttons);
    gtk_window_set_child(GTK_WINDOW(self), box);
    fill(self);
    g_signal_connect_swapped(d.which, "notify::selected", G_CALLBACK(fill), self);
    return GTK_WIDGET(self);
}
