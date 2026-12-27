#include "editor/app/pick_button.hpp"

#include <string>

#include "editor/app/gobject_util.hpp"

namespace g = mc2vr::editor::gobj;

namespace {

struct PickImpl {
    GtkWidget *stack = nullptr;   // "group" / "locked"
    GtkWidget *box = nullptr, *main = nullptr, *label = nullptr, *clear = nullptr, *open = nullptr;
    GtkWidget *locked_label = nullptr, *locked_open = nullptr;   // a locked value: a dim label + a flat ↗
    GtkWidget *popover = nullptr;   // what a click opens instead of "choose" (a child of the widget)
};

guint choose_signal, clear_signal, open_signal;

}  // namespace

struct _Mc2vrPickButton {
    GtkWidget parent_instance;
    PickImpl *d;
};

G_DEFINE_FINAL_TYPE(Mc2vrPickButton, mc2vr_pick_button, GTK_TYPE_WIDGET)

static void mc2vr_pick_button_init(Mc2vrPickButton *self)
{
    self->d = new PickImpl;
    PickImpl &d = *self->d;
    d.box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(d.box, "linked");
    d.main = gtk_button_new();
    gtk_widget_set_hexpand(d.main, TRUE);
    GtkWidget *inner = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    d.label = g::label("");
    gtk_label_set_ellipsize(GTK_LABEL(d.label), PANGO_ELLIPSIZE_MIDDLE);
    gtk_widget_set_hexpand(d.label, TRUE);
    gtk_box_append(GTK_BOX(inner), d.label);
    gtk_box_append(GTK_BOX(inner), gtk_image_new_from_icon_name("document-edit-symbolic"));
    gtk_button_set_child(GTK_BUTTON(d.main), inner);
    gtk_accessible_update_relation(GTK_ACCESSIBLE(d.main), GTK_ACCESSIBLE_RELATION_LABELLED_BY, d.label, nullptr, -1);
    g_signal_connect_swapped(d.main, "clicked", G_CALLBACK(+[](Mc2vrPickButton *self) {
        if (self->d->popover)
            gtk_popover_popup(GTK_POPOVER(self->d->popover));
        else
            g_signal_emit(self, choose_signal, 0);
    }), self);
    d.clear = g::icon_button("edit-clear-symbolic", "Clear (None)");
    gtk_widget_set_visible(d.clear, FALSE);
    g_signal_connect_swapped(d.clear, "clicked", G_CALLBACK(+[](Mc2vrPickButton *self) {
        g_signal_emit(self, clear_signal, 0);
    }), self);
    d.open = g::icon_button("go-next-symbolic", "Open");
    gtk_widget_set_visible(d.open, FALSE);
    g_signal_connect_swapped(d.open, "clicked", G_CALLBACK(+[](Mc2vrPickButton *self) {
        g_signal_emit(self, open_signal, 0);
    }), self);
    gtk_box_append(GTK_BOX(d.box), d.main);
    gtk_box_append(GTK_BOX(d.box), d.clear);
    gtk_box_append(GTK_BOX(d.box), d.open);
    // locked: the dim label the other disabled fields use, a flat ↗ beside it
    GtkWidget *locked = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
    d.locked_label = g::label("", "dim-label");
    gtk_label_set_selectable(GTK_LABEL(d.locked_label), TRUE);
    gtk_label_set_ellipsize(GTK_LABEL(d.locked_label), PANGO_ELLIPSIZE_MIDDLE);
    gtk_widget_set_hexpand(d.locked_label, TRUE);
    d.locked_open = g::icon_button("go-next-symbolic", "Open");
    gtk_button_set_has_frame(GTK_BUTTON(d.locked_open), FALSE);
    gtk_widget_set_visible(d.locked_open, FALSE);
    g_signal_connect_swapped(d.locked_open, "clicked", G_CALLBACK(+[](Mc2vrPickButton *self) {
        g_signal_emit(self, open_signal, 0);
    }), self);
    gtk_box_append(GTK_BOX(locked), d.locked_label);
    gtk_box_append(GTK_BOX(locked), d.locked_open);
    d.stack = gtk_stack_new();
    gtk_stack_set_hhomogeneous(GTK_STACK(d.stack), FALSE);
    gtk_stack_set_vhomogeneous(GTK_STACK(d.stack), FALSE);
    gtk_stack_add_named(GTK_STACK(d.stack), d.box, "group");
    gtk_stack_add_named(GTK_STACK(d.stack), locked, "locked");
    g::set_child(GTK_WIDGET(self), d.stack);
}

// the popover (a native child the layout manager skips) is placed here
static void mc2vr_pick_button_size_allocate(GtkWidget *widget, int width, int height, int baseline)
{
    GTK_WIDGET_CLASS(mc2vr_pick_button_parent_class)->size_allocate(widget, width, height, baseline);
    if (GtkWidget *p = MC2VR_PICK_BUTTON(widget)->d->popover)
        gtk_popover_present(GTK_POPOVER(p));
}

static void mc2vr_pick_button_dispose(GObject *obj)
{
    MC2VR_PICK_BUTTON(obj)->d->popover = nullptr;   // unparented with the other children
    g::clear_children(GTK_WIDGET(obj));
    G_OBJECT_CLASS(mc2vr_pick_button_parent_class)->dispose(obj);
}

static void mc2vr_pick_button_finalize(GObject *obj)
{
    delete MC2VR_PICK_BUTTON(obj)->d;
    G_OBJECT_CLASS(mc2vr_pick_button_parent_class)->finalize(obj);
}

static void mc2vr_pick_button_class_init(Mc2vrPickButtonClass *klass)
{
    G_OBJECT_CLASS(klass)->dispose = mc2vr_pick_button_dispose;
    G_OBJECT_CLASS(klass)->finalize = mc2vr_pick_button_finalize;
    GTK_WIDGET_CLASS(klass)->size_allocate = mc2vr_pick_button_size_allocate;
    choose_signal = g_signal_new("choose", MC2VR_TYPE_PICK_BUTTON, G_SIGNAL_RUN_LAST, 0, nullptr, nullptr, nullptr, G_TYPE_NONE, 0);
    clear_signal = g_signal_new("clear", MC2VR_TYPE_PICK_BUTTON, G_SIGNAL_RUN_LAST, 0, nullptr, nullptr, nullptr, G_TYPE_NONE, 0);
    open_signal = g_signal_new("open", MC2VR_TYPE_PICK_BUTTON, G_SIGNAL_RUN_LAST, 0, nullptr, nullptr, nullptr, G_TYPE_NONE, 0);
    gtk_widget_class_set_layout_manager_type(GTK_WIDGET_CLASS(klass), GTK_TYPE_BIN_LAYOUT);
    gtk_widget_class_set_css_name(GTK_WIDGET_CLASS(klass), "mc2vr-pick-button");
}

GtkWidget *mc2vr_pick_button_new(void)
{
    return GTK_WIDGET(g_object_new(MC2VR_TYPE_PICK_BUTTON, nullptr));
}

void mc2vr_pick_button_set_value(Mc2vrPickButton *self, const char *name, const char *hash, gboolean none)
{
    std::string markup;
    if (none) {
        markup = "<i>None</i>";
    } else {
        char *n = g_markup_escape_text(name ? name : "", -1), *h = g_markup_escape_text(hash ? hash : "", -1);
        markup = !*n ? h : !*h ? n : std::string(n) + "  <span alpha=\"50%\">" + h + "</span>";
        g_free(n);
        g_free(h);
    }
    gtk_label_set_markup(GTK_LABEL(self->d->label), markup.c_str());
    gtk_label_set_markup(GTK_LABEL(self->d->locked_label), markup.c_str());
    if (none)
        gtk_widget_add_css_class(self->d->label, "dim-label");
    else
        gtk_widget_remove_css_class(self->d->label, "dim-label");
}

void mc2vr_pick_button_set_choosable(Mc2vrPickButton *self, gboolean choosable, const char *tooltip)
{
    gtk_stack_set_visible_child_name(GTK_STACK(self->d->stack), choosable ? "group" : "locked");
    gtk_widget_set_tooltip_text(self->d->main, choosable ? tooltip : nullptr);
    gtk_widget_set_tooltip_text(self->d->locked_label, choosable ? nullptr : tooltip);
}

void mc2vr_pick_button_set_clear(Mc2vrPickButton *self, gboolean available)
{
    gtk_widget_set_visible(self->d->clear, available);
}

void mc2vr_pick_button_set_open(Mc2vrPickButton *self, gboolean available, const char *tooltip)
{
    for (GtkWidget *b : {self->d->open, self->d->locked_open}) {
        gtk_widget_set_visible(b, available);
        g::set_icon_button_name(b, tooltip ? tooltip : "Open");
    }
}

void mc2vr_pick_button_set_popover(Mc2vrPickButton *self, GtkWidget *popover)
{
    PickImpl &d = *self->d;
    if (d.popover)
        gtk_widget_unparent(d.popover);
    d.popover = popover;
    if (popover)
        gtk_widget_set_parent(popover, GTK_WIDGET(self));
}

void mc2vr_pick_button_popdown(Mc2vrPickButton *self)
{
    if (self->d->popover)
        gtk_popover_popdown(GTK_POPOVER(self->d->popover));
}

GtkWidget *mc2vr_pick_button_append(Mc2vrPickButton *self, const char *icon, const char *tooltip)
{
    GtkWidget *b = g::icon_button(icon, tooltip);
    gtk_box_append(GTK_BOX(self->d->box), b);
    return b;
}
