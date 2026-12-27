#include "editor/app/asset_picker.hpp"

#include <memory>

#include "editor/app/asset_browser.hpp"
#include "editor/app/gobject_util.hpp"
#include "editor/model/browser.hpp"

using namespace mc2vr::editor;
namespace g = mc2vr::editor::gobj;

namespace {

struct PickerImpl {
    std::unique_ptr<Browser> browser;
    GtkWidget *view = nullptr, *choose = nullptr;
};

guint picked_signal;

}  // namespace

struct _Mc2vrAssetPicker {
    GtkWindow parent_instance;
    PickerImpl *d;
};

G_DEFINE_FINAL_TYPE(Mc2vrAssetPicker, mc2vr_asset_picker, GTK_TYPE_WINDOW)

namespace {

void pick(Mc2vrAssetPicker *self, guint root, const std::string &id)
{
    const BrowserEntry *e = self->d->browser->find(root, id);
    if (!e)
        return;
    BrowserEntry picked = *e;
    g_signal_emit(self, picked_signal, 0, &picked);
    gtk_window_destroy(GTK_WINDOW(self));
}

void pick_selected(Mc2vrAssetPicker *self)
{
    guint root;
    std::string id;
    if (mc2vr_asset_browser_get_selected(MC2VR_ASSET_BROWSER(self->d->view), &root, &id))
        pick(self, root, id);
}

}  // namespace

static void mc2vr_asset_picker_init(Mc2vrAssetPicker *self)
{
    self->d = new PickerImpl;
}

static void mc2vr_asset_picker_finalize(GObject *obj)
{
    delete MC2VR_ASSET_PICKER(obj)->d;   // the browser widget is gone by now (window destroyed)
    G_OBJECT_CLASS(mc2vr_asset_picker_parent_class)->finalize(obj);
}

static void mc2vr_asset_picker_class_init(Mc2vrAssetPickerClass *klass)
{
    G_OBJECT_CLASS(klass)->finalize = mc2vr_asset_picker_finalize;
    picked_signal = g_signal_new("picked", MC2VR_TYPE_ASSET_PICKER, G_SIGNAL_RUN_LAST, 0, nullptr, nullptr, nullptr,
                                 G_TYPE_NONE, 1, G_TYPE_POINTER);
}

GtkWidget *mc2vr_asset_picker_new(const Project &project, const std::vector<std::string> &kinds, const char *title)
{
    auto *self = MC2VR_ASSET_PICKER(g_object_new(MC2VR_TYPE_ASSET_PICKER, nullptr));
    PickerImpl &d = *self->d;
    d.browser = std::make_unique<Browser>();
    d.browser->add_root(std::make_unique<AssetDirSource>(project));
    if (project.paths().game_data)
        d.browser->add_root(std::make_unique<StockSource>(project));
    gtk_window_set_title(GTK_WINDOW(self), title);
    gtk_window_set_modal(GTK_WINDOW(self), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(self), 560, 640);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    d.view = mc2vr_asset_browser_new(d.browser.get());
    mc2vr_asset_browser_set_picker(MC2VR_ASSET_BROWSER(d.view), kinds);
    gtk_widget_set_vexpand(d.view, TRUE);
    g_signal_connect(d.view, "asset-activated", G_CALLBACK(+[](GtkWidget *, guint root, const char *id, Mc2vrAssetPicker *self) {
        pick(self, root, id);
    }), self);
    gtk_box_append(GTK_BOX(box), d.view);
    GtkWidget *buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_halign(buttons, GTK_ALIGN_END);
    gtk_widget_set_margin_end(buttons, 8);
    gtk_widget_set_margin_bottom(buttons, 8);
    GtkWidget *cancel = gtk_button_new_with_label("Cancel");
    g_signal_connect_swapped(cancel, "clicked", G_CALLBACK(gtk_window_destroy), self);
    d.choose = gtk_button_new_with_label("Choose");
    gtk_widget_add_css_class(d.choose, "suggested-action");
    g_signal_connect_swapped(d.choose, "clicked", G_CALLBACK(pick_selected), self);
    gtk_box_append(GTK_BOX(buttons), cancel);
    gtk_box_append(GTK_BOX(buttons), d.choose);
    gtk_box_append(GTK_BOX(box), buttons);
    gtk_window_set_child(GTK_WINDOW(self), box);
    gtk_window_set_focus(GTK_WINDOW(self), mc2vr_asset_browser_get_search(MC2VR_ASSET_BROWSER(d.view)));
    return GTK_WIDGET(self);
}
