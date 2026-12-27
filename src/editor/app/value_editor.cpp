#include "editor/app/value_editor.hpp"

#include <cmath>
#include <set>
#include <string>
#include <vector>

#include "assets/assets.hpp"
#include "assets/model.hpp"
#include "assets/toml_writer.hpp"
#include "editor/app/gobject_util.hpp"
#include "editor/app/pick_button.hpp"
#include "editor/app/reference_field.hpp"
#include "editor/app/reference_list.hpp"

using namespace mc2vr::editor;
namespace g = mc2vr::editor::gobj;

namespace {

constexpr guint COMMIT_DELAY_MS = 400;

struct ValueEditorImpl {
    const Document *doc = nullptr;
    Field field;
    bool built = false;
    // what the widgets were built for
    ValueType type = ValueType::Text;
    bool editable = false;
    std::size_t count = 0;
    GtkWidget *box = nullptr;
    std::vector<GtkWidget *> spins;
    GtkWidget *reference = nullptr;   // Reference, Name: an Mc2vrReferenceField
    GtkWidget *references = nullptr;  // References: an Mc2vrReferenceList
    GtkWidget *check = nullptr, *entry = nullptr, *label = nullptr, *dropdown = nullptr, *flags_button = nullptr, *note = nullptr;
    std::vector<std::pair<std::string, GtkWidget *>> flags;
    std::vector<std::int64_t> choices;   // the drop-down's values, in order (Enum)
    std::vector<std::string> options;    // the drop-down's strings, in order (Choice)
    bool updating = false;               // setting widgets from the field: no edits
    bool typing = false;                 // the entry holds text not set yet
    std::set<std::size_t> changed;       // spins changed and not sent yet
    bool held = false;                   // a pointer button is down on a spin button
    guint timer = 0;
};

guint edited_signal, previewing_signal, message_signal, open_asset_signal;

bool text_like(ValueType t)
{
    return t == ValueType::Text || t == ValueType::String || t == ValueType::List;
}

// The digits a float needs (3..6).
int digits_for(double v)
{
    for (int d = 3; d < 6; d++) {
        double s = std::pow(10.0, d);
        if (std::fabs(std::round(v * s) / s - v) <= 5e-7 * std::max(1.0, std::fabs(v)))   // f32 precision
            return d;
    }
    return 6;
}

std::string text_of(const Field &f)
{
    switch (f.type.type) {
    case ValueType::String: return f.data.is_string() ? f.data.s : f.value;
    case ValueType::List: return list_edit_text(f);
    default: return f.editable || f.display.empty() ? f.value : f.display;
    }
}

std::string flags_label(const Field &f)
{
    std::string out;
    if (f.data.is_array())
        for (const auto &v : f.data.arr)
            out += (out.empty() ? "" : ", ") + (v.is_string() ? v.s : mc2vr::assets::toml_inline(v));
    return out;   // "": none
}

std::string tooltip_of(const Field &f)
{
    if (!f.editable)
        return f.locked;
    switch (f.type.type) {
    case ValueType::Text: return f.display.empty() ? "TOML value" : f.display;
    case ValueType::List: return "Comma-separated";
    default: return "";
    }
}

}  // namespace

struct _Mc2vrValueEditor {
    GtkWidget parent_instance;
    ValueEditorImpl *d;
};

G_DEFINE_FINAL_TYPE(Mc2vrValueEditor, mc2vr_value_editor, GTK_TYPE_WIDGET)

namespace {

void cancel_timer(ValueEditorImpl &d)
{
    if (d.timer) {
        g_source_remove(d.timer);
        d.timer = 0;
    }
}

void emit_edited(Mc2vrValueEditor *self, const Value &value)
{
    g_signal_emit(self, edited_signal, 0, &value);
}

// The changed spins' values out as one edit.
void commit_spins(Mc2vrValueEditor *self)
{
    ValueEditorImpl &d = *self->d;
    cancel_timer(d);
    if (d.changed.empty())
        return;
    std::vector<std::pair<std::size_t, double>> set;
    for (std::size_t k : d.changed)
        set.emplace_back(k, gtk_spin_button_get_value(GTK_SPIN_BUTTON(d.spins[k])));
    d.changed.clear();
    switch (d.field.type.type) {
    case ValueType::Int: emit_edited(self, Value::integer(std::llround(set[0].second))); break;
    case ValueType::Float: emit_edited(self, Value::real(set[0].second)); break;
    default: emit_edited(self, vector_value(d.field, set)); break;
    }
}

void sync(Mc2vrValueEditor *self)
{
    ValueEditorImpl &d = *self->d;
    const Field &f = d.field;
    d.updating = true;
    std::string tip = tooltip_of(f);
    gtk_widget_set_tooltip_text(GTK_WIDGET(self), tip.empty() ? nullptr : tip.c_str());
    if (d.reference)
        mc2vr_reference_field_set_field(MC2VR_REFERENCE_FIELD(d.reference), f);
    if (d.references)
        mc2vr_reference_list_set_field(MC2VR_REFERENCE_LIST(d.references), f);
    if (d.label)
        gtk_label_set_text(GTK_LABEL(d.label), text_of(f).c_str());
    if (d.entry && !d.typing)
        gtk_editable_set_text(GTK_EDITABLE(d.entry), text_of(f).c_str());
    if (d.note) {
        gtk_label_set_text(GTK_LABEL(d.note), f.display.c_str());
        gtk_widget_set_visible(d.note, !f.display.empty());
    }
    if (d.check)
        gtk_check_button_set_active(GTK_CHECK_BUTTON(d.check), field_int(f) != 0);
    if (d.changed.empty())
        for (std::size_t k = 0; k < d.spins.size(); k++) {
            double v = f.type.type == ValueType::Int ? double(field_int(f))
                     : f.type.type == ValueType::Float ? f.data.number()
                                                       : field_number(f, k);
            GtkSpinButton *s = GTK_SPIN_BUTTON(d.spins[k]);
            if (f.type.type == ValueType::Float || (f.type.type == ValueType::Vector && !f.type.integer))
                gtk_spin_button_set_digits(s, guint(digits_for(v)));
            gtk_spin_button_set_value(s, v);
        }
    if (d.dropdown && f.type.type == ValueType::Choice) {
        std::string v = f.data.is_string() ? f.data.s : std::string();
        d.options = f.type.options;
        guint selected = GTK_INVALID_LIST_POSITION;
        for (std::size_t i = 0; i < d.options.size(); i++)
            if (d.options[i] == v)
                selected = guint(i);
        if (selected == GTK_INVALID_LIST_POSITION) {   // a value not among the options
            selected = guint(d.options.size());
            d.options.push_back(v);
        }
        GListModel *m = g::string_list(d.options);
        gtk_drop_down_set_model(GTK_DROP_DOWN(d.dropdown), m);
        g_object_unref(m);
        gtk_drop_down_set_selected(GTK_DROP_DOWN(d.dropdown), selected);
    } else if (d.dropdown) {
        std::int64_t v = field_int(f);
        std::vector<std::string> names;
        d.choices.clear();
        guint selected = GTK_INVALID_LIST_POSITION;
        for (const auto &[name, value] : f.type.choices) {
            if (value == v)
                selected = guint(names.size());
            names.push_back(name);
            d.choices.push_back(value);
        }
        if (selected == GTK_INVALID_LIST_POSITION) {   // a value the enum doesn't name
            selected = guint(names.size());
            names.push_back(std::to_string(v) + " (not in " + f.type.enum_name + ")");
            d.choices.push_back(v);
        }
        GListModel *m = g::string_list(names);
        gtk_drop_down_set_model(GTK_DROP_DOWN(d.dropdown), m);
        g_object_unref(m);
        gtk_drop_down_set_selected(GTK_DROP_DOWN(d.dropdown), selected);
    }
    if (d.flags_button) {
        std::string set = flags_label(f);
        auto *b = MC2VR_PICK_BUTTON(d.flags_button);
        mc2vr_pick_button_set_value(b, set.c_str(), "", set.empty());
        mc2vr_pick_button_set_choosable(b, f.editable, f.editable ? "Edit the flags" : (f.locked.empty() ? nullptr : f.locked.c_str()));
        for (auto &[name, check] : d.flags)
            gtk_check_button_set_active(GTK_CHECK_BUTTON(check), flag_set(f, name));
    }
    d.updating = false;
}

// pointer down / up on a spin button (its +/- buttons auto-repeat while held)
gboolean on_spin_event(GtkEventControllerLegacy *, GdkEvent *event, Mc2vrValueEditor *self)
{
    GdkEventType t = gdk_event_get_event_type(event);
    if (t == GDK_BUTTON_PRESS || t == GDK_TOUCH_BEGIN) {
        self->d->held = true;
    } else if (t == GDK_BUTTON_RELEASE || t == GDK_TOUCH_END || t == GDK_TOUCH_CANCEL) {
        self->d->held = false;
        commit_spins(self);
    }
    return FALSE;
}

GtkWidget *spin(Mc2vrValueEditor *self, double lo, double hi, double step, int digits)
{
    ValueEditorImpl &d = *self->d;
    GtkWidget *s = gtk_spin_button_new_with_range(lo, hi, step);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(s), guint(digits));
    gtk_widget_set_hexpand(s, TRUE);
    g_object_set_data(G_OBJECT(s), "index", GSIZE_TO_POINTER(d.spins.size()));
    d.spins.push_back(s);
    if (!d.editable) {
        gtk_widget_set_sensitive(s, FALSE);
        return s;
    }
    g_signal_connect(s, "value-changed", G_CALLBACK(+[](GtkSpinButton *s, Mc2vrValueEditor *self) {
        ValueEditorImpl &d = *self->d;
        if (d.updating)
            return;
        d.changed.insert(GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(s), "index")));
        std::vector<double> values;   // the change in progress, every component
        for (GtkWidget *x : d.spins)
            values.push_back(gtk_spin_button_get_value(GTK_SPIN_BUTTON(x)));
        g_signal_emit(self, previewing_signal, 0, &values);
        cancel_timer(d);
        d.timer = g_timeout_add(COMMIT_DELAY_MS, +[](gpointer p) -> gboolean {
            auto *self = MC2VR_VALUE_EDITOR(p);
            self->d->timer = 0;
            if (!self->d->held)   // else the release commits
                commit_spins(self);
            return G_SOURCE_REMOVE;
        }, self);
    }), self);
    GtkEventController *legacy = gtk_event_controller_legacy_new();
    gtk_event_controller_set_propagation_phase(legacy, GTK_PHASE_CAPTURE);
    g_signal_connect(legacy, "event", G_CALLBACK(on_spin_event), self);
    gtk_widget_add_controller(s, legacy);
    GtkEventController *focus = gtk_event_controller_focus_new();
    g_signal_connect_swapped(focus, "leave", G_CALLBACK(commit_spins), self);
    gtk_widget_add_controller(s, focus);
    return s;
}

void on_entry_activate(GtkEntry *e, Mc2vrValueEditor *self)
{
    ValueEditorImpl &d = *self->d;
    if (!d.typing)
        return;   // nothing typed: nothing to set
    std::string text = gtk_editable_get_text(GTK_EDITABLE(e));
    Value v;
    try {
        switch (d.field.type.type) {
        case ValueType::String: v = Value::string(text); break;
        case ValueType::List: v = list_value(text); break;
        default: v = *mc2vr::assets::parse_toml("v = " + text, "value").get("v"); break;   // Text: inline TOML
        }
    } catch (const std::exception &ex) {
        g::emit_message(self, message_signal, std::string("not set: ") + ex.what());
        return;
    }
    d.typing = false;   // the refresh shows the value as set
    emit_edited(self, v);
}

void build(Mc2vrValueEditor *self)
{
    ValueEditorImpl &d = *self->d;
    const Field &f = d.field;
    cancel_timer(d);
    while (GtkWidget *c = gtk_widget_get_first_child(d.box))
        gtk_box_remove(GTK_BOX(d.box), c);
    d.spins.clear();
    d.flags.clear();
    d.check = d.entry = d.label = d.dropdown = d.flags_button = d.note = d.reference = d.references = nullptr;
    d.changed.clear();
    d.typing = false;
    d.held = false;
    d.type = f.type.type;
    d.editable = f.editable;
    d.count = f.type.labels.size() + f.type.choices.size() + f.type.options.size();
    d.built = true;
    const FieldType &t = f.type;
    if (text_like(t.type) && !f.editable) {
        // a disabled text: a dim label (selectable, wraps)
        d.label = g::label("", "monospace");
        gtk_widget_add_css_class(d.label, "dim-label");
        gtk_label_set_selectable(GTK_LABEL(d.label), TRUE);
        gtk_label_set_wrap(GTK_LABEL(d.label), TRUE);
        gtk_label_set_wrap_mode(GTK_LABEL(d.label), PANGO_WRAP_WORD_CHAR);
        gtk_widget_set_hexpand(d.label, TRUE);
        gtk_box_append(GTK_BOX(d.box), d.label);
        sync(self);
        return;
    }
    switch (t.type) {
    case ValueType::Reference:
    case ValueType::Name:
        d.reference = mc2vr_reference_field_new(d.doc);
        gtk_widget_set_hexpand(d.reference, TRUE);
        g_signal_connect(d.reference, "edited", G_CALLBACK(+[](GtkWidget *, gpointer v, Mc2vrValueEditor *self) {
            emit_edited(self, *static_cast<const Value *>(v));
        }), self);
        g_signal_connect(d.reference, "open-asset", G_CALLBACK(+[](GtkWidget *, const char *id, Mc2vrValueEditor *self) {
            g_signal_emit(self, open_asset_signal, 0, id);
        }), self);
        g::relay_messages(d.reference, GTK_WIDGET(self));
        gtk_box_append(GTK_BOX(d.box), d.reference);
        break;
    case ValueType::References:
        d.references = mc2vr_reference_list_new(d.doc);
        gtk_widget_set_hexpand(d.references, TRUE);
        g_signal_connect(d.references, "edited", G_CALLBACK(+[](GtkWidget *, gpointer v, Mc2vrValueEditor *self) {
            emit_edited(self, *static_cast<const Value *>(v));
        }), self);
        g_signal_connect(d.references, "open-asset", G_CALLBACK(+[](GtkWidget *, const char *id, Mc2vrValueEditor *self) {
            g_signal_emit(self, open_asset_signal, 0, id);
        }), self);
        g::relay_messages(d.references, GTK_WIDGET(self));
        gtk_box_append(GTK_BOX(d.box), d.references);
        break;
    case ValueType::Int:
        gtk_box_append(GTK_BOX(d.box), spin(self, t.min, t.max, 1, 0));
        d.note = g::label("", "dim-label");
        gtk_label_set_ellipsize(GTK_LABEL(d.note), PANGO_ELLIPSIZE_END);
        gtk_box_append(GTK_BOX(d.box), d.note);
        break;
    case ValueType::Float:
        gtk_box_append(GTK_BOX(d.box), spin(self, -1e9, 1e9, t.step > 0 ? t.step : 0.01, 3));
        break;
    case ValueType::Bool:
        d.check = gtk_check_button_new();
        gtk_widget_set_sensitive(d.check, f.editable);
        g_signal_connect(d.check, "toggled", G_CALLBACK(+[](GtkCheckButton *c, Mc2vrValueEditor *self) {
            if (!self->d->updating)
                emit_edited(self, Value::boolean(gtk_check_button_get_active(c)));
        }), self);
        gtk_box_append(GTK_BOX(d.box), d.check);
        break;
    case ValueType::Enum:
    case ValueType::Choice:
        d.dropdown = gtk_drop_down_new(nullptr, nullptr);
        gtk_widget_set_hexpand(d.dropdown, TRUE);
        gtk_widget_set_sensitive(d.dropdown, f.editable);
        g_signal_connect(d.dropdown, "notify::selected", G_CALLBACK(+[](GtkDropDown *dd, GParamSpec *, Mc2vrValueEditor *self) {
            ValueEditorImpl &d = *self->d;
            guint i = gtk_drop_down_get_selected(dd);
            if (d.updating)
                return;
            if (d.field.type.type == ValueType::Choice) {
                if (i < d.options.size() && !(d.field.data.is_string() && d.field.data.s == d.options[i]))
                    emit_edited(self, Value::string(d.options[i]));
                return;
            }
            if (i < d.choices.size() && d.choices[i] != field_int(d.field))
                emit_edited(self, Value::integer(d.choices[i]));
        }), self);
        gtk_box_append(GTK_BOX(d.box), d.dropdown);
        break;
    case ValueType::Flags: {
        // a pick button (the look of the reference controls) opening the checklist
        d.flags_button = mc2vr_pick_button_new();
        gtk_widget_set_hexpand(d.flags_button, TRUE);
        GtkWidget *list = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
        for (const mc2vr::assets::MaterialFlag &mf : mc2vr::assets::MATERIAL_FLAGS) {
            GtkWidget *c = gtk_check_button_new_with_label(mf.name);
            if (mf.mask != mf.value)   // one value of a multi-bit field: the others of it clear
                gtk_widget_set_tooltip_text(c, "Clears the others of its group");
            g_object_set_data(G_OBJECT(c), "flag", const_cast<char *>(mf.name));
            g_signal_connect(c, "toggled", G_CALLBACK(+[](GtkCheckButton *c, Mc2vrValueEditor *self) {
                if (self->d->updating)
                    return;
                const char *name = static_cast<const char *>(g_object_get_data(G_OBJECT(c), "flag"));
                emit_edited(self, flags_value(self->d->field, name, gtk_check_button_get_active(c)));
            }), self);
            gtk_box_append(GTK_BOX(list), c);
            d.flags.emplace_back(mf.name, c);
        }
        GtkWidget *pop = gtk_popover_new();
        gtk_popover_set_child(GTK_POPOVER(pop), list);
        mc2vr_pick_button_set_popover(MC2VR_PICK_BUTTON(d.flags_button), pop);
        gtk_box_append(GTK_BOX(d.box), d.flags_button);
        break;
    }
    case ValueType::Vector: {
        // a component per line ("X [spin]"), a heading per group of `columns` when rows name them
        GtkWidget *grid = gtk_grid_new();
        gtk_grid_set_column_spacing(GTK_GRID(grid), 4);
        gtk_grid_set_row_spacing(GTK_GRID(grid), 2);
        gtk_widget_set_hexpand(grid, TRUE);
        std::size_t per = t.columns > 0 ? std::size_t(t.columns) : t.labels.size();
        int y = 0;
        for (std::size_t k = 0; k < t.labels.size(); k++) {
            if (per && k % per == 0 && k / per < t.rows.size())
                gtk_grid_attach(GTK_GRID(grid), g::label(t.rows[k / per], "dim-label"), 0, y++, 2, 1);
            GtkWidget *l = g::label(t.labels[k], "dim-label");
            gtk_grid_attach(GTK_GRID(grid), l, 0, y, 1, 1);
            gtk_grid_attach(GTK_GRID(grid), t.integer ? spin(self, t.min, t.max, 1, 0) : spin(self, -1e9, 1e9, t.step > 0 ? t.step : 0.01, 3), 1, y, 1, 1);
            y++;
        }
        gtk_box_append(GTK_BOX(d.box), grid);
        break;
    }
    default: {   // Text, String, List: an entry
        d.entry = gtk_entry_new();
        gtk_editable_set_width_chars(GTK_EDITABLE(d.entry), 12);
        gtk_widget_set_hexpand(d.entry, TRUE);
        gtk_widget_add_css_class(d.entry, "monospace");
        g_signal_connect(d.entry, "changed", G_CALLBACK(+[](GtkEditable *, Mc2vrValueEditor *self) {
            if (!self->d->updating)
                self->d->typing = true;
        }), self);
        g_signal_connect(d.entry, "activate", G_CALLBACK(on_entry_activate), self);
        GtkEventController *focus = gtk_event_controller_focus_new();
        g_signal_connect(focus, "leave", G_CALLBACK(+[](GtkEventControllerFocus *, Mc2vrValueEditor *self) {
            if (self->d->typing) {   // drop what was typed and not set
                self->d->typing = false;
                sync(self);
            }
        }), self);
        gtk_widget_add_controller(d.entry, focus);
        gtk_box_append(GTK_BOX(d.box), d.entry);
        break;
    }
    }
    sync(self);
}

}  // namespace

static void mc2vr_value_editor_init(Mc2vrValueEditor *self)
{
    self->d = new ValueEditorImpl;
    self->d->box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    g::set_child(GTK_WIDGET(self), self->d->box);
}

// a hidden inspector sends its pending change
static void mc2vr_value_editor_unmap(GtkWidget *widget)
{
    commit_spins(MC2VR_VALUE_EDITOR(widget));
    GTK_WIDGET_CLASS(mc2vr_value_editor_parent_class)->unmap(widget);
}

static void mc2vr_value_editor_dispose(GObject *obj)
{
    cancel_timer(*MC2VR_VALUE_EDITOR(obj)->d);
    g::clear_children(GTK_WIDGET(obj));
    G_OBJECT_CLASS(mc2vr_value_editor_parent_class)->dispose(obj);
}

static void mc2vr_value_editor_finalize(GObject *obj)
{
    delete MC2VR_VALUE_EDITOR(obj)->d;
    G_OBJECT_CLASS(mc2vr_value_editor_parent_class)->finalize(obj);
}

static void mc2vr_value_editor_class_init(Mc2vrValueEditorClass *klass)
{
    G_OBJECT_CLASS(klass)->dispose = mc2vr_value_editor_dispose;
    G_OBJECT_CLASS(klass)->finalize = mc2vr_value_editor_finalize;
    GTK_WIDGET_CLASS(klass)->unmap = mc2vr_value_editor_unmap;
    edited_signal = g_signal_new("edited", MC2VR_TYPE_VALUE_EDITOR, G_SIGNAL_RUN_LAST, 0, nullptr, nullptr, nullptr,
                                 G_TYPE_NONE, 1, G_TYPE_POINTER);
    previewing_signal = g_signal_new("previewing", MC2VR_TYPE_VALUE_EDITOR, G_SIGNAL_RUN_LAST, 0, nullptr, nullptr, nullptr,
                                     G_TYPE_NONE, 1, G_TYPE_POINTER);
    message_signal = g::add_message_signal(MC2VR_TYPE_VALUE_EDITOR);
    open_asset_signal = g_signal_new("open-asset", MC2VR_TYPE_VALUE_EDITOR, G_SIGNAL_RUN_LAST, 0, nullptr, nullptr, nullptr,
                                     G_TYPE_NONE, 1, G_TYPE_STRING);
    gtk_widget_class_set_layout_manager_type(GTK_WIDGET_CLASS(klass), GTK_TYPE_BIN_LAYOUT);
    gtk_widget_class_set_css_name(GTK_WIDGET_CLASS(klass), "mc2vr-value-editor");
}

GtkWidget *mc2vr_value_editor_new(const Document *doc)
{
    auto *self = MC2VR_VALUE_EDITOR(g_object_new(MC2VR_TYPE_VALUE_EDITOR, nullptr));
    self->d->doc = doc;
    return GTK_WIDGET(self);
}

void mc2vr_value_editor_set_field(Mc2vrValueEditor *self, const Field &field)
{
    ValueEditorImpl &d = *self->d;
    bool same = d.built && field.type.type == d.type && field.editable == d.editable &&
                field.type.labels.size() + field.type.choices.size() + field.type.options.size() == d.count;
    d.field = field;
    if (same)
        sync(self);
    else
        build(self);
}

void mc2vr_value_editor_commit(Mc2vrValueEditor *self)
{
    commit_spins(self);
}

void mc2vr_value_editor_refused(Mc2vrValueEditor *self)
{
    ValueEditorImpl &d = *self->d;
    cancel_timer(d);
    d.changed.clear();
    if (d.entry) {
        d.typing = true;   // the entry still holds the typing: fix it, or leave to drop it
        return;
    }
    sync(self);
}
