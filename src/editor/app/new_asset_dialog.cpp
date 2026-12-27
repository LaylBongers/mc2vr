#include "editor/app/new_asset_dialog.hpp"

#include <string>
#include <vector>

#include "assets/assets.hpp"
#include "editor/app/asset_picker.hpp"
#include "editor/app/gobject_util.hpp"
#include "editor/app/pick_button.hpp"
#include "editor/model/browser.hpp"

using namespace mc2vr::editor;
namespace g = mc2vr::editor::gobj;

namespace {

struct DialogImpl {
    Project *project = nullptr;
    GtkWidget *category = nullptr, *kind = nullptr, *name = nullptr, *inherits = nullptr, *error = nullptr;
    std::vector<std::string> kinds;   // the kind dropdown's
    std::string parent;               // the chosen parent ("" = none)
    GtkWidget *picker = nullptr;      // an open asset picker (weak)
};

guint created_signal;

}  // namespace

struct _Mc2vrNewAssetDialog {
    GtkWindow parent_instance;
    DialogImpl *d;
};

G_DEFINE_FINAL_TYPE(Mc2vrNewAssetDialog, mc2vr_new_asset_dialog, GTK_TYPE_WINDOW)

namespace {

const mc2vr::assets::Category &selected_category(DialogImpl &d)
{
    guint i = gtk_drop_down_get_selected(GTK_DROP_DOWN(d.category));
    const auto &cats = mc2vr::assets::CATEGORIES;
    return cats[i < cats.size() ? i : 0];
}

std::string selected_kind(DialogImpl &d)
{
    guint i = gtk_drop_down_get_selected(GTK_DROP_DOWN(d.kind));
    return i < d.kinds.size() ? d.kinds[i] : std::string();
}

// `inherits` only for the inheriting kinds; a parent of another kind goes
void update_inherits(DialogImpl &d)
{
    std::string k = selected_kind(d);
    bool inheriting = k == "model" || k == "template";
    if (!inheriting)
        d.parent.clear();
    auto *b = MC2VR_PICK_BUTTON(d.inherits);
    mc2vr_pick_button_set_value(b, d.parent.c_str(), "", d.parent.empty());
    mc2vr_pick_button_set_choosable(b, inheriting, inheriting ? ("Choose a " + k).c_str() : nullptr);
    mc2vr_pick_button_set_clear(b, inheriting && !d.parent.empty());
}

void fill_kinds(DialogImpl &d)
{
    d.kinds = mc2vr::assets::category_kinds(selected_category(d));
    GListModel *m = g::string_list(d.kinds);
    gtk_drop_down_set_model(GTK_DROP_DOWN(d.kind), m);
    g_object_unref(m);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(d.kind), 0);
    update_inherits(d);
}

void on_create(Mc2vrNewAssetDialog *self)
{
    DialogImpl &d = *self->d;
    NewAsset a;
    a.category = selected_category(d).dir;
    a.kind = selected_kind(d);
    a.name = gtk_editable_get_text(GTK_EDITABLE(d.name));
    a.inherits = d.parent;
    std::string file;
    try {
        file = d.project->create(a);
    } catch (const std::exception &e) {
        gtk_label_set_text(GTK_LABEL(d.error), e.what());
        gtk_widget_set_visible(d.error, TRUE);
        return;
    }
    g_signal_emit(self, created_signal, 0, file.c_str());
    gtk_window_destroy(GTK_WINDOW(self));
}

GtkWidget *row_label(const char *text)
{
    GtkWidget *l = g::label(text, nullptr, 1);
    gtk_widget_set_valign(l, GTK_ALIGN_CENTER);
    return l;
}

}  // namespace

static void mc2vr_new_asset_dialog_init(Mc2vrNewAssetDialog *self)
{
    self->d = new DialogImpl;
    DialogImpl &d = *self->d;
    gtk_window_set_title(GTK_WINDOW(self), "New asset");
    gtk_window_set_modal(GTK_WINDOW(self), TRUE);
    gtk_window_set_resizable(GTK_WINDOW(self), FALSE);
    gtk_window_set_default_size(GTK_WINDOW(self), 460, -1);

    std::vector<std::string> cats;
    for (const auto &c : mc2vr::assets::CATEGORIES)
        cats.push_back(c.dir);
    d.category = gtk_drop_down_new(g::string_list(cats), nullptr);   // takes the model
    d.kind = gtk_drop_down_new(nullptr, nullptr);
    d.name = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(d.name), "engine name");
    gtk_widget_set_hexpand(d.name, TRUE);
    d.inherits = mc2vr_pick_button_new();
    g_signal_connect_swapped(d.inherits, "choose", G_CALLBACK(+[](Mc2vrNewAssetDialog *self) {
        DialogImpl &d = *self->d;
        if (d.picker)
            gtk_window_destroy(GTK_WINDOW(d.picker));
        std::string k = selected_kind(d);
        d.picker = mc2vr_asset_picker_new(*d.project, {k}, ("Choose a " + k).c_str());
        g_object_add_weak_pointer(G_OBJECT(d.picker), reinterpret_cast<gpointer *>(&d.picker));
        g_signal_connect_object(d.picker, "picked", G_CALLBACK(+[](GtkWidget *, gpointer entry, gpointer p) {
            DialogImpl &d = *MC2VR_NEW_ASSET_DIALOG(p)->d;
            d.parent = static_cast<const BrowserEntry *>(entry)->name;
            update_inherits(d);
        }), self, G_CONNECT_DEFAULT);
        gtk_window_set_transient_for(GTK_WINDOW(d.picker), GTK_WINDOW(self));
        gtk_window_present(GTK_WINDOW(d.picker));
    }), self);
    g_signal_connect_swapped(d.inherits, "clear", G_CALLBACK(+[](Mc2vrNewAssetDialog *self) {
        self->d->parent.clear();
        update_inherits(*self->d);
    }), self);
    d.error = g::label("");
    gtk_label_set_wrap(GTK_LABEL(d.error), TRUE);
    gtk_widget_add_css_class(d.error, "error");
    gtk_widget_set_visible(d.error, FALSE);
    g_signal_connect_swapped(d.category, "notify::selected", G_CALLBACK(+[](gpointer p) {
        fill_kinds(*MC2VR_NEW_ASSET_DIALOG(p)->d);
    }), self);
    g_signal_connect_swapped(d.kind, "notify::selected", G_CALLBACK(+[](gpointer p) {
        update_inherits(*MC2VR_NEW_ASSET_DIALOG(p)->d);
    }), self);
    g_signal_connect_swapped(d.name, "activate", G_CALLBACK(on_create), self);

    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 10);
    const char *labels[] = {"Category", "Kind", "Name", "Inherits"};
    GtkWidget *fields[] = {d.category, d.kind, d.name, d.inherits};
    for (int i = 0; i < 4; i++) {
        gtk_grid_attach(GTK_GRID(grid), row_label(labels[i]), 0, i, 1, 1);
        gtk_grid_attach(GTK_GRID(grid), fields[i], 1, i, 1, 1);
    }
    GtkWidget *note = g::label("Saved as <category>/<name>.toml", "dim-label");
    gtk_label_set_wrap(GTK_LABEL(note), TRUE);

    GtkWidget *cancel = gtk_button_new_with_label("Cancel");
    g_signal_connect_swapped(cancel, "clicked", G_CALLBACK(gtk_window_destroy), self);
    GtkWidget *create = gtk_button_new_with_label("Create");
    gtk_widget_add_css_class(create, "suggested-action");
    g_signal_connect_swapped(create, "clicked", G_CALLBACK(on_create), self);
    GtkWidget *buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_halign(buttons, GTK_ALIGN_END);
    gtk_box_append(GTK_BOX(buttons), cancel);
    gtk_box_append(GTK_BOX(buttons), create);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    for (auto m : {&gtk_widget_set_margin_start, &gtk_widget_set_margin_end, &gtk_widget_set_margin_top,
                   &gtk_widget_set_margin_bottom})
        (*m)(box, 14);
    gtk_box_append(GTK_BOX(box), grid);
    gtk_box_append(GTK_BOX(box), note);
    gtk_box_append(GTK_BOX(box), d.error);
    gtk_box_append(GTK_BOX(box), buttons);
    gtk_window_set_child(GTK_WINDOW(self), box);
    gtk_window_set_default_widget(GTK_WINDOW(self), create);
    fill_kinds(d);
}

static void mc2vr_new_asset_dialog_dispose(GObject *obj)
{
    if (GtkWidget *picker = MC2VR_NEW_ASSET_DIALOG(obj)->d->picker)
        gtk_window_destroy(GTK_WINDOW(picker));
    G_OBJECT_CLASS(mc2vr_new_asset_dialog_parent_class)->dispose(obj);
}

static void mc2vr_new_asset_dialog_finalize(GObject *obj)
{
    delete MC2VR_NEW_ASSET_DIALOG(obj)->d;
    G_OBJECT_CLASS(mc2vr_new_asset_dialog_parent_class)->finalize(obj);
}

static void mc2vr_new_asset_dialog_class_init(Mc2vrNewAssetDialogClass *klass)
{
    G_OBJECT_CLASS(klass)->dispose = mc2vr_new_asset_dialog_dispose;
    G_OBJECT_CLASS(klass)->finalize = mc2vr_new_asset_dialog_finalize;
    created_signal = g_signal_new("created", MC2VR_TYPE_NEW_ASSET_DIALOG, G_SIGNAL_RUN_LAST, 0, nullptr, nullptr,
                                  nullptr, G_TYPE_NONE, 1, G_TYPE_STRING);
}

GtkWidget *mc2vr_new_asset_dialog_new(GtkWindow *parent, Project *project, const char *category)
{
    auto *self = MC2VR_NEW_ASSET_DIALOG(g_object_new(MC2VR_TYPE_NEW_ASSET_DIALOG, nullptr));
    self->d->project = project;
    if (parent)
        gtk_window_set_transient_for(GTK_WINDOW(self), parent);
    const auto &cats = mc2vr::assets::CATEGORIES;
    for (std::size_t i = 0; category && i < cats.size(); i++)
        if (std::string(category) == cats[i].dir)
            gtk_drop_down_set_selected(GTK_DROP_DOWN(self->d->category), guint(i));
    return GTK_WIDGET(self);
}
