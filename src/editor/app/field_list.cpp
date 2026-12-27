#include "editor/app/field_list.hpp"

#include <string>

#include "editor/app/badge.hpp"
#include "editor/app/gobject_util.hpp"
#include "editor/app/value_editor.hpp"
#include "editor/model/outline.hpp"

using namespace mc2vr::editor;
namespace g = mc2vr::editor::gobj;

namespace {

struct Row {
    Field field;
    GtkWidget *name, *value, *reset, *badge;
};

struct FieldListImpl {
    Document *doc = nullptr;
    GtkWidget *grid = nullptr;
    std::vector<Row *> rows;   // owned
};

guint message_signal, open_asset_signal, previewing_signal;

}  // namespace

struct _Mc2vrFieldList {
    GtkWidget parent_instance;
    FieldListImpl *d;
};

G_DEFINE_FINAL_TYPE(Mc2vrFieldList, mc2vr_field_list, GTK_TYPE_WIDGET)

namespace {

void sync_row(Row &r)
{
    const Field &f = r.field;
    gtk_label_set_text(GTK_LABEL(r.name), f.name.c_str());
    gtk_widget_set_tooltip_text(r.name, (join_path(f.path) + " · " + value_type_name(f.type.type)).c_str());
    mc2vr_value_editor_set_field(MC2VR_VALUE_EDITOR(r.value), f);
    gtk_widget_set_visible(r.reset, f.editable && f.origin == Origin::ThisLayer && f.path.size() > 1);
    mc2vr_badge_set(r.badge, f.origin, f.source);
}

Row *row_of(gpointer widget)
{
    return static_cast<Row *>(g_object_get_data(G_OBJECT(widget), "row"));
}

void build_rows(Mc2vrFieldList *self, const std::vector<Field> &fields)
{
    FieldListImpl &d = *self->d;
    while (GtkWidget *c = gtk_widget_get_first_child(d.grid))
        gtk_grid_remove(GTK_GRID(d.grid), c);
    for (Row *r : d.rows)
        delete r;
    d.rows.clear();
    int y = 0;
    for (const Field &f : fields) {
        auto *r = new Row;
        r->field = f;
        r->name = g::label("", "monospace");
        gtk_widget_set_valign(r->name, GTK_ALIGN_START);
        gtk_widget_set_margin_top(r->name, 6);
        r->value = mc2vr_value_editor_new(d.doc);
        gtk_widget_set_hexpand(r->value, TRUE);
        g_object_set_data(G_OBJECT(r->value), "row", r);
        g_signal_connect(r->value, "edited", G_CALLBACK(+[](Mc2vrValueEditor *v, gpointer value, Mc2vrFieldList *self) {
            try {
                self->d->doc->set_value(row_of(v)->field.path, *static_cast<const Value *>(value));
            } catch (const std::exception &ex) {
                mc2vr_value_editor_refused(v);
                g_signal_emit(self, message_signal, 0, (std::string("not set: ") + ex.what()).c_str());
            }
        }), self);
        g::relay_messages(r->value, GTK_WIDGET(self));
        g_signal_connect(r->value, "previewing", G_CALLBACK(+[](Mc2vrValueEditor *v, gpointer values, Mc2vrFieldList *self) {
            g_signal_emit(self, previewing_signal, 0, &row_of(v)->field.path, values);
        }), self);
        g_signal_connect(r->value, "open-asset", G_CALLBACK(+[](GtkWidget *, const char *id, Mc2vrFieldList *self) {
            g_signal_emit(self, open_asset_signal, 0, id);
        }), self);
        r->reset = g::icon_button("edit-undo-symbolic", "Reset to inherited");
        gtk_button_set_has_frame(GTK_BUTTON(r->reset), FALSE);
        gtk_widget_set_valign(r->reset, GTK_ALIGN_START);
        g_object_set_data(G_OBJECT(r->reset), "row", r);
        g_signal_connect(r->reset, "clicked", G_CALLBACK(+[](GtkButton *b, Mc2vrFieldList *self) {
            try {
                self->d->doc->reset_property(row_of(b)->field.path);
            } catch (const std::exception &ex) {
                g_signal_emit(self, message_signal, 0, (std::string("not reset: ") + ex.what()).c_str());
            }
        }), self);
        r->badge = mc2vr_badge_new();
        gtk_widget_set_valign(r->badge, GTK_ALIGN_START);
        gtk_widget_set_margin_top(r->badge, 6);
        gtk_grid_attach(GTK_GRID(d.grid), r->name, 0, y, 1, 1);
        gtk_grid_attach(GTK_GRID(d.grid), r->value, 1, y, 1, 1);
        gtk_grid_attach(GTK_GRID(d.grid), r->reset, 2, y, 1, 1);
        gtk_grid_attach(GTK_GRID(d.grid), r->badge, 3, y, 1, 1);
        d.rows.push_back(r);
        sync_row(*r);
        y++;
    }
}

}  // namespace

static void mc2vr_field_list_init(Mc2vrFieldList *self)
{
    self->d = new FieldListImpl;
    self->d->grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(self->d->grid), 6);
    gtk_grid_set_row_spacing(GTK_GRID(self->d->grid), 2);
    g::set_child(GTK_WIDGET(self), self->d->grid);
}

static void mc2vr_field_list_dispose(GObject *obj)
{
    g::clear_children(GTK_WIDGET(obj));
    G_OBJECT_CLASS(mc2vr_field_list_parent_class)->dispose(obj);
}

static void mc2vr_field_list_finalize(GObject *obj)
{
    FieldListImpl *d = MC2VR_FIELD_LIST(obj)->d;
    for (Row *r : d->rows)
        delete r;
    delete d;
    G_OBJECT_CLASS(mc2vr_field_list_parent_class)->finalize(obj);
}

static void mc2vr_field_list_class_init(Mc2vrFieldListClass *klass)
{
    G_OBJECT_CLASS(klass)->dispose = mc2vr_field_list_dispose;
    G_OBJECT_CLASS(klass)->finalize = mc2vr_field_list_finalize;
    message_signal = g::add_message_signal(MC2VR_TYPE_FIELD_LIST);
    open_asset_signal = g_signal_new("open-asset", MC2VR_TYPE_FIELD_LIST, G_SIGNAL_RUN_LAST, 0, nullptr, nullptr,
                                     nullptr, G_TYPE_NONE, 1, G_TYPE_STRING);
    previewing_signal = g_signal_new("previewing", MC2VR_TYPE_FIELD_LIST, G_SIGNAL_RUN_LAST, 0, nullptr, nullptr, nullptr,
                                     G_TYPE_NONE, 2, G_TYPE_POINTER, G_TYPE_POINTER);
    gtk_widget_class_set_layout_manager_type(GTK_WIDGET_CLASS(klass), GTK_TYPE_BIN_LAYOUT);
    gtk_widget_class_set_css_name(GTK_WIDGET_CLASS(klass), "mc2vr-field-list");
}

GtkWidget *mc2vr_field_list_new(Document *doc)
{
    auto *self = MC2VR_FIELD_LIST(g_object_new(MC2VR_TYPE_FIELD_LIST, nullptr));
    self->d->doc = doc;
    return GTK_WIDGET(self);
}

void mc2vr_field_list_set_fields(Mc2vrFieldList *self, const std::vector<Field> &fields)
{
    FieldListImpl &d = *self->d;
    bool same = fields.size() == d.rows.size();
    for (std::size_t i = 0; same && i < fields.size(); i++)
        same = fields[i].path == d.rows[i]->field.path;
    if (!same) {
        mc2vr_field_list_commit(self);   // a pending change of the rows going away
        build_rows(self, fields);
        return;
    }
    for (std::size_t i = 0; i < fields.size(); i++) {
        d.rows[i]->field = fields[i];
        sync_row(*d.rows[i]);
    }
}

void mc2vr_field_list_commit(Mc2vrFieldList *self)
{
    for (Row *r : self->d->rows)
        mc2vr_value_editor_commit(MC2VR_VALUE_EDITOR(r->value));
}
