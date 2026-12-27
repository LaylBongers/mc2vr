#include "editor/app/reference_field.hpp"

#include <memory>

#include "editor/app/asset_picker.hpp"
#include "editor/app/gobject_util.hpp"
#include "editor/app/list_picker.hpp"
#include "editor/app/node_picker.hpp"
#include "editor/app/pick_button.hpp"
#include "editor/model/browser.hpp"

using namespace mc2vr::editor;
namespace g = mc2vr::editor::gobj;
using Target = FieldType::Target;

namespace {

struct ReferenceImpl {
    const Document *doc = nullptr;
    Field field;
    GtkWidget *button = nullptr;   // an Mc2vrPickButton
    bool item = false;             // a list item: a pick goes out as "picked" (raw), not "edited"
    GtkWidget *dialog = nullptr;   // an open picker / name dialog (weak)
};

guint edited_signal, open_asset_signal, message_signal, picked_signal;

void present(GtkWidget *owner, GtkWidget *dialog)
{
    if (GtkRoot *root = gtk_widget_get_root(owner))
        if (GTK_IS_WINDOW(root))
            gtk_window_set_transient_for(GTK_WINDOW(dialog), GTK_WINDOW(root));
    gtk_window_present(GTK_WINDOW(dialog));
}

std::string what(const Field &f)
{
    switch (f.type.ref) {
    case Target::Node: return "node";
    case Target::Component: return "component";
    default: return f.type.kinds.empty() ? "asset" : f.type.kinds.front();
    }
}

}  // namespace

GtkWidget *mc2vr_reference_pick(GtkWidget *owner, const Document *doc, const Field &field,
                                std::function<void(const std::string &)> done,
                                std::function<void(const std::string &)> message)
{
    struct Ctx {
        const Document *doc;
        Field field;
        std::function<void(const std::string &)> done, message;
    };
    auto *ctx = new Ctx{doc, field, std::move(done), std::move(message)};
    GtkWidget *w = nullptr;
    switch (field.type.ref) {
    case Target::Asset:
        w = mc2vr_asset_picker_new(doc->project(), field.type.kinds, ("Choose a " + what(field)).c_str());
        g_signal_connect(w, "picked", G_CALLBACK(+[](GtkWidget *, gpointer entry, Ctx *c) {
            try {
                c->done(c->doc->reference_value(c->field, *static_cast<const BrowserEntry *>(entry)));
            } catch (const std::exception &e) {
                c->message(std::string("not set: ") + e.what());
            }
        }), ctx);
        break;
    case Target::Node:
        w = mc2vr_node_picker_new(doc, field);
        g_signal_connect(w, "picked", G_CALLBACK(+[](GtkWidget *, const char *node, Ctx *c) { c->done(node); }), ctx);
        break;
    case Target::Component:
        w = mc2vr_list_picker_new(doc->parent_components(), "Choose a component");
        g_signal_connect(w, "picked", G_CALLBACK(+[](GtkWidget *, const char *s, Ctx *c) { c->done(s); }), ctx);
        break;
    }
    g_object_set_data_full(G_OBJECT(w), "pick-context", ctx, [](gpointer p) { delete static_cast<Ctx *>(p); });
    present(owner, w);
    return w;
}

struct _Mc2vrReferenceField {
    GtkWidget parent_instance;
    ReferenceImpl *d;
};

G_DEFINE_FINAL_TYPE(Mc2vrReferenceField, mc2vr_reference_field, GTK_TYPE_WIDGET)

namespace {

bool can_open(const ReferenceImpl &d, const NameParts &p)
{
    if (p.none)
        return false;
    if (d.field.type.type == ValueType::Name)
        return !d.field.link.empty();
    switch (d.field.type.ref) {
    case Target::Asset: return !d.doc->link_of(d.field, d.field.data).empty();
    case Target::Node: return !d.field.type.model.empty();
    default: return false;
    }
}

void sync(Mc2vrReferenceField *self)
{
    ReferenceImpl &d = *self->d;
    const Field &f = d.field;
    auto *b = MC2VR_PICK_BUTTON(d.button);
    NameParts p = name_parts(f);
    mc2vr_pick_button_set_value(b, p.name.c_str(), p.hash.c_str(), p.none);
    bool reference = f.type.type == ValueType::Reference;
    std::string tip = f.editable ? (reference ? "Choose a " + what(f) : std::string("Edit: a name or 8 hex digits")) : f.locked;
    mc2vr_pick_button_set_choosable(b, f.editable, tip.empty() ? nullptr : tip.c_str());
    mc2vr_pick_button_set_clear(b, f.type.clearable && f.editable && !p.none);
    mc2vr_pick_button_set_open(b, can_open(d, p), nullptr);
}

void emit_edited(Mc2vrReferenceField *self, const std::string &toml)
{
    g_signal_emit(self, edited_signal, 0, toml.c_str());
}

void close_dialog(ReferenceImpl &d)
{
    if (d.dialog)
        gtk_window_destroy(GTK_WINDOW(d.dialog));
}

void track_dialog(Mc2vrReferenceField *self, GtkWidget *dialog)
{
    ReferenceImpl &d = *self->d;
    d.dialog = dialog;
    g_object_add_weak_pointer(G_OBJECT(dialog), reinterpret_cast<gpointer *>(&d.dialog));
}

void choose_reference(Mc2vrReferenceField *self)
{
    close_dialog(*self->d);
    // the picker's callbacks reach the field through a weak ref (it may go away first)
    std::shared_ptr<GWeakRef> weak(new GWeakRef, [](GWeakRef *w) {
        g_weak_ref_clear(w);
        delete w;
    });
    g_weak_ref_init(weak.get(), self);
    auto alive = [weak]() { return static_cast<Mc2vrReferenceField *>(g_weak_ref_get(weak.get())); };
    GtkWidget *w = mc2vr_reference_pick(GTK_WIDGET(self), self->d->doc, self->d->field,
        [alive](const std::string &value) {
            if (Mc2vrReferenceField *s = alive()) {
                if (s->d->item)
                    g_signal_emit(s, picked_signal, 0, value.c_str());
                else
                    emit_edited(s, string_text(value));
                g_object_unref(s);
            }
        },
        [alive](const std::string &msg) {
            if (Mc2vrReferenceField *s = alive()) {
                g::emit_message(s, message_signal, msg);
                g_object_unref(s);
            }
        });
    track_dialog(self, w);
}

// A small dialog: a name or 8 hex digits.
void edit_name(Mc2vrReferenceField *self)
{
    ReferenceImpl &d = *self->d;
    close_dialog(d);
    GtkWidget *win = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(win), d.field.name.c_str());
    gtk_window_set_modal(GTK_WINDOW(win), TRUE);
    gtk_window_set_resizable(GTK_WINDOW(win), FALSE);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_start(box, 12);
    gtk_widget_set_margin_end(box, 12);
    gtk_widget_set_margin_top(box, 12);
    gtk_widget_set_margin_bottom(box, 12);
    GtkWidget *entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry), "name or 8 hex digits");
    gtk_editable_set_width_chars(GTK_EDITABLE(entry), 32);
    NameParts p = name_parts(d.field);
    gtk_editable_set_text(GTK_EDITABLE(entry), p.none ? "" : p.name.empty() ? p.hash.c_str() : p.name.c_str());
    GtkWidget *error = g::label("", "error");
    gtk_widget_set_visible(error, FALSE);
    GtkWidget *buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_halign(buttons, GTK_ALIGN_END);
    GtkWidget *cancel = gtk_button_new_with_label("Cancel");
    GtkWidget *ok = gtk_button_new_with_label("Set");
    gtk_widget_add_css_class(ok, "suggested-action");
    gtk_box_append(GTK_BOX(buttons), cancel);
    gtk_box_append(GTK_BOX(buttons), ok);
    gtk_box_append(GTK_BOX(box), entry);
    gtk_box_append(GTK_BOX(box), error);
    gtk_box_append(GTK_BOX(box), buttons);
    gtk_window_set_child(GTK_WINDOW(win), box);
    g_object_set_data(G_OBJECT(win), "entry", entry);
    g_object_set_data(G_OBJECT(win), "error", error);
    g_signal_connect_swapped(cancel, "clicked", G_CALLBACK(gtk_window_destroy), win);
    auto accept = +[](GtkWidget *w, Mc2vrReferenceField *self) {
        GtkWidget *win = GTK_WIDGET(gtk_widget_get_root(w));
        GtkWidget *entry = GTK_WIDGET(g_object_get_data(G_OBJECT(win), "entry"));
        GtkWidget *error = GTK_WIDGET(g_object_get_data(G_OBJECT(win), "error"));
        try {
            std::string toml = self->d->doc->name_text(gtk_editable_get_text(GTK_EDITABLE(entry)));
            gtk_window_destroy(GTK_WINDOW(win));
            emit_edited(self, toml);
        } catch (const std::exception &e) {
            gtk_label_set_text(GTK_LABEL(error), e.what());
            gtk_widget_set_visible(error, TRUE);
        }
    };
    g_signal_connect_object(ok, "clicked", G_CALLBACK(accept), self, G_CONNECT_DEFAULT);
    g_signal_connect_object(entry, "activate", G_CALLBACK(accept), self, G_CONNECT_DEFAULT);
    present(GTK_WIDGET(self), win);
    track_dialog(self, win);
}

void open(Mc2vrReferenceField *self)
{
    ReferenceImpl &d = *self->d;
    const Field &f = d.field;
    if (f.type.type == ValueType::Reference && f.type.ref == Target::Node) {
        NameParts p = name_parts(f);
        d.doc->show_node(f, p.name.empty() ? p.hash : p.name);
        return;
    }
    std::string link = f.type.type == ValueType::Name ? f.link : d.doc->link_of(f, f.data);
    if (!link.empty())
        g_signal_emit(self, open_asset_signal, 0, link.c_str());
}

}  // namespace

static void mc2vr_reference_field_init(Mc2vrReferenceField *self)
{
    self->d = new ReferenceImpl;
    ReferenceImpl &d = *self->d;
    d.button = mc2vr_pick_button_new();
    g_signal_connect_swapped(d.button, "choose", G_CALLBACK(+[](Mc2vrReferenceField *self) {
        if (self->d->field.type.type == ValueType::Reference)
            choose_reference(self);
        else
            edit_name(self);
    }), self);
    g_signal_connect_swapped(d.button, "clear", G_CALLBACK(+[](Mc2vrReferenceField *self) {
        emit_edited(self, clear_text(self->d->field));
    }), self);
    g_signal_connect_swapped(d.button, "open", G_CALLBACK(open), self);
    g::set_child(GTK_WIDGET(self), d.button);
}

static void mc2vr_reference_field_dispose(GObject *obj)
{
    close_dialog(*MC2VR_REFERENCE_FIELD(obj)->d);
    g::clear_children(GTK_WIDGET(obj));
    G_OBJECT_CLASS(mc2vr_reference_field_parent_class)->dispose(obj);
}

static void mc2vr_reference_field_finalize(GObject *obj)
{
    delete MC2VR_REFERENCE_FIELD(obj)->d;
    G_OBJECT_CLASS(mc2vr_reference_field_parent_class)->finalize(obj);
}

static void mc2vr_reference_field_class_init(Mc2vrReferenceFieldClass *klass)
{
    G_OBJECT_CLASS(klass)->dispose = mc2vr_reference_field_dispose;
    G_OBJECT_CLASS(klass)->finalize = mc2vr_reference_field_finalize;
    edited_signal = g_signal_new("edited", MC2VR_TYPE_REFERENCE_FIELD, G_SIGNAL_RUN_LAST, 0, nullptr, nullptr, nullptr,
                                 G_TYPE_NONE, 1, G_TYPE_STRING);
    open_asset_signal = g_signal_new("open-asset", MC2VR_TYPE_REFERENCE_FIELD, G_SIGNAL_RUN_LAST, 0, nullptr, nullptr,
                                     nullptr, G_TYPE_NONE, 1, G_TYPE_STRING);
    message_signal = g::add_message_signal(MC2VR_TYPE_REFERENCE_FIELD);
    picked_signal = g_signal_new("picked", MC2VR_TYPE_REFERENCE_FIELD, G_SIGNAL_RUN_LAST, 0, nullptr, nullptr, nullptr,
                                 G_TYPE_NONE, 1, G_TYPE_STRING);
    gtk_widget_class_set_layout_manager_type(GTK_WIDGET_CLASS(klass), GTK_TYPE_BIN_LAYOUT);
    gtk_widget_class_set_css_name(GTK_WIDGET_CLASS(klass), "mc2vr-reference-field");
}

GtkWidget *mc2vr_reference_field_new(const Document *doc)
{
    auto *self = MC2VR_REFERENCE_FIELD(g_object_new(MC2VR_TYPE_REFERENCE_FIELD, nullptr));
    self->d->doc = doc;
    return GTK_WIDGET(self);
}

void mc2vr_reference_field_set_item_mode(Mc2vrReferenceField *self, gboolean item)
{
    self->d->item = item;
}

GtkWidget *mc2vr_reference_field_append(Mc2vrReferenceField *self, const char *icon, const char *tooltip)
{
    return mc2vr_pick_button_append(MC2VR_PICK_BUTTON(self->d->button), icon, tooltip);
}

void mc2vr_reference_field_set_field(Mc2vrReferenceField *self, const Field &field)
{
    self->d->field = field;
    sync(self);
}
