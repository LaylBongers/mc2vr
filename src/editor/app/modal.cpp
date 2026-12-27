#include "editor/app/modal.hpp"

namespace mc2vr::editor::modal {

GtkWidget *setup(GtkWindow *window, const char *title, GtkWidget *content, const char *ok_label,
                 void (*on_ok)(GtkWindow *))
{
    gtk_window_set_title(window, title);
    gtk_window_set_modal(window, TRUE);
    gtk_window_set_destroy_with_parent(window, TRUE);
    // Escape closes (GtkWindow's own window.close action)
    GtkEventController *keys = gtk_shortcut_controller_new();
    gtk_shortcut_controller_add_shortcut(GTK_SHORTCUT_CONTROLLER(keys),
                                         gtk_shortcut_new(gtk_keyval_trigger_new(GDK_KEY_Escape, GdkModifierType(0)),
                                                          gtk_named_action_new("window.close")));
    gtk_widget_add_controller(GTK_WIDGET(window), keys);
    GtkWidget *cancel = gtk_button_new_with_label("Cancel");
    g_signal_connect_swapped(cancel, "clicked", G_CALLBACK(gtk_window_close), window);
    GtkWidget *ok = gtk_button_new_with_label(ok_label);
    gtk_widget_add_css_class(ok, "suggested-action");
    g_signal_connect_swapped(ok, "clicked", G_CALLBACK(on_ok), window);
    GtkWidget *buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_halign(buttons, GTK_ALIGN_END);
    gtk_box_append(GTK_BOX(buttons), cancel);
    gtk_box_append(GTK_BOX(buttons), ok);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_start(box, 12);
    gtk_widget_set_margin_end(box, 12);
    gtk_widget_set_margin_top(box, 12);
    gtk_widget_set_margin_bottom(box, 12);
    gtk_widget_set_vexpand(content, TRUE);
    gtk_box_append(GTK_BOX(box), content);
    gtk_box_append(GTK_BOX(box), buttons);
    gtk_window_set_child(window, box);
    gtk_window_set_default_widget(window, ok);
    return ok;
}

void present(GtkWindow *window, GtkWidget *owner)
{
    if (owner)
        if (GtkRoot *root = gtk_widget_get_root(owner); root && GTK_IS_WINDOW(root))
            gtk_window_set_transient_for(window, GTK_WINDOW(root));
    gtk_window_present(window);
}

}  // namespace mc2vr::editor::modal
