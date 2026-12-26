#include "editor/app/record_list.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <vector>

#include "editor/app/component.hpp"
#include "editor/app/gobject_util.hpp"

using namespace mc2vr::editor;
namespace g = mc2vr::editor::gobj;

namespace {

constexpr guint COMMIT_DELAY_MS = 400;

struct RecordsImpl {
    Document *doc = nullptr;
    GtkWidget *list = nullptr, *parent = nullptr, *fields = nullptr;
    std::array<GtkWidget *, 6> spins{};   // offset x y z, rotation x y z
    std::vector<std::string> names;
    bool filled = false;
    bool updating = false;     // setting widgets from the document: no edits
    std::string pending;       // the record whose previewed values aren't committed yet ("" = none)
    bool held = false;         // a pointer button is down on a spin button
    guint commit_timer = 0;
};

}  // namespace

struct _Mc2vrRecordList {
    GtkWidget parent_instance;
    RecordsImpl *d;
};

static void record_list_component_init(Mc2vrComponentInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(Mc2vrRecordList, mc2vr_record_list, GTK_TYPE_WIDGET,
                              G_IMPLEMENT_INTERFACE(MC2VR_TYPE_COMPONENT, record_list_component_init))

namespace {

void spin_values(RecordsImpl &d, std::array<double, 3> &off, std::array<double, 3> &rot)
{
    for (std::size_t k = 0; k < 3; k++) {
        off[k] = gtk_spin_button_get_value(GTK_SPIN_BUTTON(d.spins[k]));
        rot[k] = gtk_spin_button_get_value(GTK_SPIN_BUTTON(d.spins[3 + k]));
    }
}

void cancel_timer(RecordsImpl &d)
{
    if (d.commit_timer) {
        g_source_remove(d.commit_timer);
        d.commit_timer = 0;
    }
}

// The previewed values into the layer: one edit (one undo step) for the whole change.
void commit(Mc2vrRecordList *self)
{
    RecordsImpl &d = *self->d;
    cancel_timer(d);
    if (d.pending.empty() || !d.doc)
        return;
    std::string name = std::move(d.pending);
    d.pending.clear();
    std::array<double, 3> off, rot;
    spin_values(d, off, rot);
    try {
        d.doc->set_record(name, off, rot);
    } catch (const std::exception &e) {
        mc2vr_component_message(MC2VR_COMPONENT(self), e.what());
    }
}

void load_record_fields(Mc2vrRecordList *self)
{
    RecordsImpl &d = *self->d;
    auto r = d.doc->record(d.doc->selected_record());
    d.updating = true;
    gtk_widget_set_sensitive(d.fields, r.has_value());
    gtk_widget_set_visible(d.fields, !d.names.empty());
    if (r) {
        for (std::size_t k = 0; k < 3; k++) {
            gtk_spin_button_set_value(GTK_SPIN_BUTTON(d.spins[k]), r->offset[k]);
            gtk_spin_button_set_value(GTK_SPIN_BUTTON(d.spins[3 + k]), r->rotation[k]);
        }
        gtk_label_set_text(GTK_LABEL(d.parent), ("parent: " + r->parent).c_str());
    } else {
        gtk_label_set_text(GTK_LABEL(d.parent), "");
    }
    d.updating = false;
}

// A spin button changed: preview at once, commit at the end of the change.
void on_spin(GtkSpinButton *, Mc2vrRecordList *self)
{
    RecordsImpl &d = *self->d;
    if (d.updating || d.doc->selected_record().empty())
        return;
    d.pending = d.doc->selected_record();
    std::array<double, 3> off, rot;
    spin_values(d, off, rot);
    d.doc->preview_record(d.pending, off, rot);   // false (nothing drawn): the commit shows it
    cancel_timer(d);
    d.commit_timer = g_timeout_add(COMMIT_DELAY_MS, +[](gpointer p) -> gboolean {
        auto *self = MC2VR_RECORD_LIST(p);
        self->d->commit_timer = 0;
        if (!self->d->held)   // else the release commits
            commit(self);
        return G_SOURCE_REMOVE;
    }, self);
}

// pointer down / up on a spin button (its +/- buttons auto-repeat while held)
gboolean on_spin_event(GtkEventControllerLegacy *, GdkEvent *event, Mc2vrRecordList *self)
{
    GdkEventType t = gdk_event_get_event_type(event);
    if (t == GDK_BUTTON_PRESS || t == GDK_TOUCH_BEGIN) {
        self->d->held = true;
    } else if (t == GDK_BUTTON_RELEASE || t == GDK_TOUCH_END || t == GDK_TOUCH_CANCEL) {
        self->d->held = false;
        commit(self);
    }
    return FALSE;
}

void on_record_row(GtkListBox *, GtkListBoxRow *row, Mc2vrRecordList *self)
{
    RecordsImpl &d = *self->d;
    if (d.updating || !row)
        return;
    int i = gtk_list_box_row_get_index(row);
    if (i >= 0 && std::size_t(i) < d.names.size()) {
        commit(self);   // the former record's values first
        d.doc->select_record(d.names[std::size_t(i)]);
        load_record_fields(self);
    }
}

GtkWidget *labeled_spin(Mc2vrRecordList *self, std::size_t idx, const char *text, double lo, double hi, double step,
                        int digits)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    GtkWidget *l = gtk_label_new(text);
    gtk_widget_set_size_request(l, 14, -1);
    GtkWidget *s = gtk_spin_button_new_with_range(lo, hi, step);
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(s), guint(digits));
    gtk_widget_set_hexpand(s, TRUE);
    g_signal_connect(s, "value-changed", G_CALLBACK(on_spin), self);
    GtkEventController *legacy = gtk_event_controller_legacy_new();
    gtk_event_controller_set_propagation_phase(legacy, GTK_PHASE_CAPTURE);
    g_signal_connect(legacy, "event", G_CALLBACK(on_spin_event), self);
    gtk_widget_add_controller(s, legacy);
    GtkEventController *focus = gtk_event_controller_focus_new();
    g_signal_connect_swapped(focus, "leave", G_CALLBACK(commit), self);
    gtk_widget_add_controller(s, focus);
    self->d->spins[idx] = s;
    gtk_box_append(GTK_BOX(box), l);
    gtk_box_append(GTK_BOX(box), s);
    return box;
}

}  // namespace

static void mc2vr_record_list_init(Mc2vrRecordList *self)
{
    self->d = new RecordsImpl;
    RecordsImpl &d = *self->d;
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_box_append(GTK_BOX(box), g::label("Records", "heading"));
    d.list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(d.list), GTK_SELECTION_SINGLE);
    gtk_widget_add_css_class(d.list, "boxed-list");
    g_signal_connect(d.list, "row-selected", G_CALLBACK(on_record_row), self);
    gtk_box_append(GTK_BOX(box), d.list);
    d.fields = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    d.parent = g::label("", "dim");
    gtk_box_append(GTK_BOX(d.fields), d.parent);
    gtk_box_append(GTK_BOX(d.fields), g::label("offset (m, from the parent's rest origin, model axes)", "dim"));
    const char *axes[] = {"X", "Y", "Z"};
    for (std::size_t k = 0; k < 3; k++)
        gtk_box_append(GTK_BOX(d.fields), labeled_spin(self, k, axes[k], -5, 5, 0.005, 4));
    gtk_box_append(GTK_BOX(d.fields), g::label("rotation (XYZ Euler degrees, model axes)", "dim"));
    for (std::size_t k = 0; k < 3; k++)
        gtk_box_append(GTK_BOX(d.fields), labeled_spin(self, 3 + k, axes[k], -360, 360, 1, 2));
    gtk_box_append(GTK_BOX(box), d.fields);
    g::set_child(GTK_WIDGET(self), box);
}

// a hidden tab (or a closing one) commits what it previewed
static void mc2vr_record_list_unmap(GtkWidget *widget)
{
    commit(MC2VR_RECORD_LIST(widget));
    GTK_WIDGET_CLASS(mc2vr_record_list_parent_class)->unmap(widget);
}

static void mc2vr_record_list_dispose(GObject *obj)
{
    cancel_timer(*MC2VR_RECORD_LIST(obj)->d);
    g::clear_children(GTK_WIDGET(obj));
    G_OBJECT_CLASS(mc2vr_record_list_parent_class)->dispose(obj);
}

static void mc2vr_record_list_finalize(GObject *obj)
{
    delete MC2VR_RECORD_LIST(obj)->d;
    G_OBJECT_CLASS(mc2vr_record_list_parent_class)->finalize(obj);
}

static void mc2vr_record_list_class_init(Mc2vrRecordListClass *klass)
{
    G_OBJECT_CLASS(klass)->dispose = mc2vr_record_list_dispose;
    G_OBJECT_CLASS(klass)->finalize = mc2vr_record_list_finalize;
    GTK_WIDGET_CLASS(klass)->unmap = mc2vr_record_list_unmap;
    gtk_widget_class_set_layout_manager_type(GTK_WIDGET_CLASS(klass), GTK_TYPE_BIN_LAYOUT);
    gtk_widget_class_set_css_name(GTK_WIDGET_CLASS(klass), "mc2vr-records");
}

// Content: the names and the fields (not while a change is previewed: the spin buttons hold it).
// Selection: the selected row and its fields. Preview: the values of another's preview (the
// gizmo's drag); the list's own is ignored.
static void record_list_refresh(Mc2vrComponent *component, Mc2vrChange change)
{
    auto *self = MC2VR_RECORD_LIST(component);
    RecordsImpl &d = *self->d;
    if (!(change & (MC2VR_CHANGE_CONTENT | MC2VR_CHANGE_SELECTION))) {
        // another's preview (the viewport's gizmo drag): its values shown live
        const std::optional<Record> &p = d.doc->previewed();
        if ((change & MC2VR_CHANGE_PREVIEW) && d.pending.empty() && p && p->name == d.doc->selected_record()) {
            d.updating = true;
            for (std::size_t k = 0; k < 3; k++) {
                gtk_spin_button_set_value(GTK_SPIN_BUTTON(d.spins[k]), p->offset[k]);
                gtk_spin_button_set_value(GTK_SPIN_BUTTON(d.spins[3 + k]), p->rotation[k]);
            }
            d.updating = false;
        }
        return;
    }
    std::vector<std::string> names;
    for (const Record &r : d.doc->records())
        names.push_back(r.name);
    d.updating = true;
    if (names != d.names || !d.filled) {
        d.names = names;
        d.filled = true;
        while (GtkWidget *c = gtk_widget_get_first_child(d.list))
            gtk_list_box_remove(GTK_LIST_BOX(d.list), c);
        for (const std::string &n : names) {
            GtkWidget *l = g::label(n, "prop-name");
            gtk_widget_set_margin_start(l, 6);
            gtk_widget_set_margin_top(l, 3);
            gtk_widget_set_margin_bottom(l, 3);
            gtk_list_box_append(GTK_LIST_BOX(d.list), l);
        }
        if (names.empty())
            gtk_list_box_append(GTK_LIST_BOX(d.list), g::label("(this file defines no records)", "dim"));
    }
    auto it = std::find(names.begin(), names.end(), d.doc->selected_record());
    if (it != names.end())
        gtk_list_box_select_row(GTK_LIST_BOX(d.list),
                                gtk_list_box_get_row_at_index(GTK_LIST_BOX(d.list), int(it - names.begin())));
    else
        gtk_list_box_unselect_all(GTK_LIST_BOX(d.list));   // a node picked in the viewport, not a record
    d.updating = false;
    if (d.pending.empty() || d.pending != d.doc->selected_record())
        load_record_fields(self);
}

static void record_list_component_init(Mc2vrComponentInterface *iface)
{
    iface->refresh = record_list_refresh;
    iface->commit = [](Mc2vrComponent *c) { commit(MC2VR_RECORD_LIST(c)); };
}

GtkWidget *mc2vr_record_list_new(Document *doc)
{
    auto *self = MC2VR_RECORD_LIST(g_object_new(MC2VR_TYPE_RECORD_LIST, nullptr));
    self->d->doc = doc;
    record_list_refresh(MC2VR_COMPONENT(self), MC2VR_CHANGE_CONTENT);
    return GTK_WIDGET(self);
}
