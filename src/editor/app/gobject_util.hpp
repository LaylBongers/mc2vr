// Small helpers for the editor's GObject widget classes (docs/editor.md "Widgets"): each widget
// is a GtkWidget subclass laid out by a GtkBinLayout around one child, with its C++ state in an
// `Impl` owned by the instance (created in _init, deleted in _finalize).
#pragma once

#include <gtk/gtk.h>

#include <string>
#include <vector>

namespace mc2vr::editor::gobj {

// Makes `child` the widget's only child (the class uses GTK_TYPE_BIN_LAYOUT).
inline void set_child(GtkWidget *self, GtkWidget *child)
{
    while (GtkWidget *c = gtk_widget_get_first_child(self))
        gtk_widget_unparent(c);
    if (child)
        gtk_widget_set_parent(child, self);
}

// For dispose: unparents every child.
inline void clear_children(GtkWidget *self)
{
    while (GtkWidget *c = gtk_widget_get_first_child(self))
        gtk_widget_unparent(c);
}

// A "message" signal (one string: a status line text), as every editor widget has.
inline guint add_message_signal(GType type)
{
    return g_signal_new("message", type, G_SIGNAL_RUN_LAST, 0, nullptr, nullptr, nullptr, G_TYPE_NONE, 1,
                        G_TYPE_STRING);
}

inline void emit_message(gpointer self, guint signal, const std::string &text)
{
    g_signal_emit(self, signal, 0, text.c_str());
}

// Re-emits `from`'s "message" on `to`.
inline void relay_messages(GtkWidget *from, GtkWidget *to)
{
    g_signal_connect_object(from, "message", G_CALLBACK(+[](GObject *, const char *text, gpointer to) {
        g_signal_emit_by_name(to, "message", text);
    }), to, G_CONNECT_DEFAULT);
}

inline GListModel *string_list(const std::vector<std::string> &items)
{
    GtkStringList *l = gtk_string_list_new(nullptr);
    for (const std::string &s : items)
        gtk_string_list_append(l, s.c_str());
    return G_LIST_MODEL(l);
}

inline GtkWidget *label(const std::string &text, const char *css_class = nullptr, float xalign = 0)
{
    GtkWidget *l = gtk_label_new(text.c_str());
    gtk_label_set_xalign(GTK_LABEL(l), xalign);
    if (css_class)
        gtk_widget_add_css_class(l, css_class);
    return l;
}

}  // namespace mc2vr::editor::gobj
