#include "editor/app/reference_list.hpp"

#include <memory>
#include <string>
#include <vector>

#include "editor/app/gobject_util.hpp"
#include "editor/app/pick_button.hpp"
#include "editor/app/reference_field.hpp"

using namespace mc2vr::editor;
namespace g = mc2vr::editor::gobj;

namespace {

struct ReferenceListImpl {
    const Document *doc = nullptr;
    Field field;
    std::vector<std::string> items;
    GtkWidget *button = nullptr;    // the summary (an Mc2vrPickButton)
    GtkWidget *rows = nullptr, *add = nullptr;
    GtkWidget *dialog = nullptr;    // an open picker (weak)
};

guint edited_signal, open_asset_signal, message_signal;

int index_of(gpointer widget)
{
    return GPOINTER_TO_INT(g_object_get_data(G_OBJECT(widget), "index"));
}

}  // namespace

struct _Mc2vrReferenceList {
    GtkWidget parent_instance;
    ReferenceListImpl *d;
};

G_DEFINE_FINAL_TYPE(Mc2vrReferenceList, mc2vr_reference_list, GTK_TYPE_WIDGET)

namespace {

void write(Mc2vrReferenceList *self, const std::vector<std::string> &items)
{
    Value v = strings_value(items);
    g_signal_emit(self, edited_signal, 0, &v);
}


void rebuild(Mc2vrReferenceList *self)
{
    ReferenceListImpl &d = *self->d;
    const Field &f = d.field;
    while (GtkWidget *c = gtk_widget_get_first_child(d.rows))
        gtk_box_remove(GTK_BOX(d.rows), c);
    d.items = list_items(f);
    int n = int(d.items.size());
    for (int i = 0; i < n; i++) {
        // the item: a reference field of its own (resolution, Open, the picker, the locked look),
        // the row's up / down / remove joined to it
        Field item = f;
        item.type.type = ValueType::Reference;
        item.type.clearable = false;
        item.data = Value::string(d.items[std::size_t(i)]);
        item.display.clear();
        item.link.clear();
        GtkWidget *row = mc2vr_reference_field_new(d.doc);
        auto *rf = MC2VR_REFERENCE_FIELD(row);
        mc2vr_reference_field_set_item_mode(rf, TRUE);
        g_object_set_data(G_OBJECT(row), "index", GINT_TO_POINTER(i));
        g_signal_connect(row, "picked", G_CALLBACK(+[](GtkWidget *row, const char *value, Mc2vrReferenceList *self) {
            std::vector<std::string> items = self->d->items;
            items[std::size_t(index_of(row))] = value;
            write(self, items);
        }), self);
        g_signal_connect(row, "open-asset", G_CALLBACK(+[](GtkWidget *, const char *id, Mc2vrReferenceList *self) {
            g_signal_emit(self, open_asset_signal, 0, id);
        }), self);
        g::relay_messages(row, GTK_WIDGET(self));
        if (f.type.ordered) {
            GtkWidget *up = mc2vr_reference_field_append(rf, "go-up-symbolic", "Move up");
            GtkWidget *down = mc2vr_reference_field_append(rf, "go-down-symbolic", "Move down");
            gtk_widget_set_visible(up, i > 0);
            gtk_widget_set_visible(down, i + 1 < n);
            g_object_set_data(G_OBJECT(up), "index", GINT_TO_POINTER(i));
            g_object_set_data(G_OBJECT(down), "index", GINT_TO_POINTER(i));
            auto move = +[](GtkButton *b, Mc2vrReferenceList *self) {
                int i = index_of(b), j = i + (g_object_get_data(G_OBJECT(b), "down") ? 1 : -1);
                std::vector<std::string> items = self->d->items;
                if (j < 0 || j >= int(items.size()))
                    return;
                std::swap(items[std::size_t(i)], items[std::size_t(j)]);
                write(self, items);
            };
            g_object_set_data(G_OBJECT(down), "down", GINT_TO_POINTER(1));
            g_signal_connect(up, "clicked", G_CALLBACK(move), self);
            g_signal_connect(down, "clicked", G_CALLBACK(move), self);
        }
        GtkWidget *remove = mc2vr_reference_field_append(rf, "list-remove-symbolic", "Remove");
        g_object_set_data(G_OBJECT(remove), "index", GINT_TO_POINTER(i));
        g_signal_connect(remove, "clicked", G_CALLBACK(+[](GtkButton *b, Mc2vrReferenceList *self) {
            std::vector<std::string> items = self->d->items;
            items.erase(items.begin() + index_of(b));
            write(self, items);
        }), self);
        mc2vr_reference_field_set_field(rf, item);
        gtk_box_append(GTK_BOX(d.rows), row);
    }
    // the summary: None, the one item, or the names
    auto *summary = MC2VR_PICK_BUTTON(d.button);
    if (n == 1) {
        NameParts p = item_parts(f, Value::string(d.items[0]));
        mc2vr_pick_button_set_value(summary, p.name.c_str(), p.hash.c_str(), FALSE);
    } else {
        std::string names;
        for (const std::string &it : d.items) {
            NameParts p = item_parts(f, Value::string(it));
            names += (names.empty() ? "" : ", ") + (p.name.empty() ? p.hash : p.name);
        }
        mc2vr_pick_button_set_value(summary, names.c_str(), "", n == 0);
    }
    mc2vr_pick_button_set_choosable(summary, f.editable, f.editable ? "Edit the list" : (f.locked.empty() ? nullptr : f.locked.c_str()));
    mc2vr_pick_button_set_clear(summary, f.editable && n > 0);
    mc2vr_pick_button_set_open(summary, FALSE, nullptr);
    if (!f.editable)
        mc2vr_pick_button_popdown(summary);
}

// Add: the field's picker, the pick appended.
void add(Mc2vrReferenceList *self)
{
    ReferenceListImpl &d = *self->d;
    if (d.dialog)
        gtk_window_destroy(GTK_WINDOW(d.dialog));
    std::shared_ptr<GWeakRef> weak(new GWeakRef, [](GWeakRef *w) {
        g_weak_ref_clear(w);
        delete w;
    });
    g_weak_ref_init(weak.get(), self);
    auto alive = [weak]() { return static_cast<Mc2vrReferenceList *>(g_weak_ref_get(weak.get())); };
    d.dialog = mc2vr_reference_pick(GTK_WIDGET(self), d.doc, d.field,
        [alive](const std::string &value) {
            if (Mc2vrReferenceList *s = alive()) {
                std::vector<std::string> items = s->d->items;
                items.push_back(value);
                write(s, items);
                g_object_unref(s);
            }
        },
        [alive](const std::string &msg) {
            if (Mc2vrReferenceList *s = alive()) {
                g::emit_message(s, message_signal, msg);
                g_object_unref(s);
            }
        });
    g_object_add_weak_pointer(G_OBJECT(d.dialog), reinterpret_cast<gpointer *>(&d.dialog));
}

}  // namespace

static void mc2vr_reference_list_init(Mc2vrReferenceList *self)
{
    self->d = new ReferenceListImpl;
    ReferenceListImpl &d = *self->d;
    d.button = mc2vr_pick_button_new();
    g_signal_connect_swapped(d.button, "clear", G_CALLBACK(+[](Mc2vrReferenceList *self) { write(self, {}); }), self);
    g::set_child(GTK_WIDGET(self), d.button);
    // the list editor, opened from the summary (as the flags' checklist)
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_size_request(box, 320, -1);
    d.rows = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_box_append(GTK_BOX(box), d.rows);
    d.add = gtk_button_new();
    GtkWidget *inner = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_append(GTK_BOX(inner), gtk_image_new_from_icon_name("list-add-symbolic"));
    gtk_box_append(GTK_BOX(inner), gtk_label_new("Add"));
    gtk_button_set_child(GTK_BUTTON(d.add), inner);
    g_signal_connect_swapped(d.add, "clicked", G_CALLBACK(add), self);
    gtk_box_append(GTK_BOX(box), d.add);
    GtkWidget *popover = gtk_popover_new();
    gtk_popover_set_child(GTK_POPOVER(popover), box);
    mc2vr_pick_button_set_popover(MC2VR_PICK_BUTTON(d.button), popover);
}

static void mc2vr_reference_list_dispose(GObject *obj)
{
    ReferenceListImpl &d = *MC2VR_REFERENCE_LIST(obj)->d;
    if (d.dialog)
        gtk_window_destroy(GTK_WINDOW(d.dialog));
    g::clear_children(GTK_WIDGET(obj));
    G_OBJECT_CLASS(mc2vr_reference_list_parent_class)->dispose(obj);
}

static void mc2vr_reference_list_finalize(GObject *obj)
{
    delete MC2VR_REFERENCE_LIST(obj)->d;
    G_OBJECT_CLASS(mc2vr_reference_list_parent_class)->finalize(obj);
}

static void mc2vr_reference_list_class_init(Mc2vrReferenceListClass *klass)
{
    G_OBJECT_CLASS(klass)->dispose = mc2vr_reference_list_dispose;
    G_OBJECT_CLASS(klass)->finalize = mc2vr_reference_list_finalize;
    edited_signal = g_signal_new("edited", MC2VR_TYPE_REFERENCE_LIST, G_SIGNAL_RUN_LAST, 0, nullptr, nullptr, nullptr,
                                 G_TYPE_NONE, 1, G_TYPE_POINTER);
    open_asset_signal = g_signal_new("open-asset", MC2VR_TYPE_REFERENCE_LIST, G_SIGNAL_RUN_LAST, 0, nullptr, nullptr,
                                     nullptr, G_TYPE_NONE, 1, G_TYPE_STRING);
    message_signal = g::add_message_signal(MC2VR_TYPE_REFERENCE_LIST);
    gtk_widget_class_set_layout_manager_type(GTK_WIDGET_CLASS(klass), GTK_TYPE_BIN_LAYOUT);
    gtk_widget_class_set_css_name(GTK_WIDGET_CLASS(klass), "mc2vr-reference-list");
}

GtkWidget *mc2vr_reference_list_new(const Document *doc)
{
    auto *self = MC2VR_REFERENCE_LIST(g_object_new(MC2VR_TYPE_REFERENCE_LIST, nullptr));
    self->d->doc = doc;
    return GTK_WIDGET(self);
}

void mc2vr_reference_list_set_field(Mc2vrReferenceList *self, const Field &field)
{
    self->d->field = field;
    rebuild(self);
}
