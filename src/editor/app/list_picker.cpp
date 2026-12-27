#include "editor/app/list_picker.hpp"

#include "editor/app/gobject_util.hpp"

namespace g = mc2vr::editor::gobj;

namespace {

struct ListPickerImpl {
    GtkSingleSelection *sel = nullptr;   // owned by the list view
};

guint picked_signal;

}  // namespace

struct _Mc2vrListPicker {
    GtkWindow parent_instance;
    ListPickerImpl *d;
};

G_DEFINE_FINAL_TYPE(Mc2vrListPicker, mc2vr_list_picker, GTK_TYPE_WINDOW)

namespace {

void choose(Mc2vrListPicker *self)
{
    auto *item = GTK_STRING_OBJECT(gtk_single_selection_get_selected_item(self->d->sel));
    if (!item)
        return;
    std::string s = gtk_string_object_get_string(item);
    g_signal_emit(self, picked_signal, 0, s.c_str());
    gtk_window_destroy(GTK_WINDOW(self));
}

}  // namespace

static void mc2vr_list_picker_init(Mc2vrListPicker *self)
{
    self->d = new ListPickerImpl;
}

static void mc2vr_list_picker_finalize(GObject *obj)
{
    delete MC2VR_LIST_PICKER(obj)->d;
    G_OBJECT_CLASS(mc2vr_list_picker_parent_class)->finalize(obj);
}

static void mc2vr_list_picker_class_init(Mc2vrListPickerClass *klass)
{
    G_OBJECT_CLASS(klass)->finalize = mc2vr_list_picker_finalize;
    picked_signal = g_signal_new("picked", MC2VR_TYPE_LIST_PICKER, G_SIGNAL_RUN_LAST, 0, nullptr, nullptr, nullptr,
                                 G_TYPE_NONE, 1, G_TYPE_STRING);
}

GtkWidget *mc2vr_list_picker_new(const std::vector<std::string> &items, const char *title)
{
    auto *self = MC2VR_LIST_PICKER(g_object_new(MC2VR_TYPE_LIST_PICKER, nullptr));
    gtk_window_set_title(GTK_WINDOW(self), title);
    gtk_window_set_modal(GTK_WINDOW(self), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(self), 360, 480);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_start(box, 8);
    gtk_widget_set_margin_end(box, 8);
    gtk_widget_set_margin_top(box, 8);
    gtk_widget_set_margin_bottom(box, 8);
    GtkWidget *search = gtk_search_entry_new();
    gtk_box_append(GTK_BOX(box), search);
    GtkStringFilter *filter = gtk_string_filter_new(gtk_property_expression_new(GTK_TYPE_STRING_OBJECT, nullptr, "string"));
    g_object_bind_property(search, "text", filter, "search", G_BINDING_DEFAULT);
    GtkFilterListModel *filtered = gtk_filter_list_model_new(g::string_list(items), GTK_FILTER(filter));
    self->d->sel = gtk_single_selection_new(G_LIST_MODEL(filtered));
    GtkListItemFactory *f = gtk_signal_list_item_factory_new();
    g_signal_connect(f, "setup", G_CALLBACK(+[](GtkSignalListItemFactory *, GtkListItem *li, gpointer) {
        gtk_list_item_set_child(li, g::label(""));
    }), nullptr);
    g_signal_connect(f, "bind", G_CALLBACK(+[](GtkSignalListItemFactory *, GtkListItem *li, gpointer) {
        gtk_label_set_text(GTK_LABEL(gtk_list_item_get_child(li)),
                           gtk_string_object_get_string(GTK_STRING_OBJECT(gtk_list_item_get_item(li))));
    }), nullptr);
    GtkWidget *view = gtk_list_view_new(GTK_SELECTION_MODEL(self->d->sel), f);
    gtk_widget_add_css_class(view, "navigation-sidebar");
    g_signal_connect_swapped(view, "activate", G_CALLBACK(choose), self);
    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), view);
    gtk_widget_set_vexpand(scroll, TRUE);
    gtk_box_append(GTK_BOX(box), scroll);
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
    gtk_window_set_focus(GTK_WINDOW(self), search);
    return GTK_WIDGET(self);
}
