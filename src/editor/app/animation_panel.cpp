#include "editor/app/animation_panel.hpp"

#include <cmath>
#include <cstdio>
#include <set>
#include <string>
#include <vector>

#include "assets/animation.hpp"
#include "editor/app/asset_picker.hpp"
#include "editor/app/component.hpp"
#include "editor/app/gobject_util.hpp"
#include "editor/app/modal.hpp"
#include "editor/app/pick_button.hpp"

using namespace mc2vr::editor;
namespace g = mc2vr::editor::gobj;
namespace modal = mc2vr::editor::modal;

namespace {

struct PanelImpl {
    Document *doc = nullptr;
    GtkWidget *facts = nullptr;                   // a grid of name / value labels
    GtkWidget *skeleton = nullptr;                // Mc2vrPickButton
    GtkWidget *play = nullptr, *scale = nullptr, *position = nullptr;
    GtkWidget *vehicle = nullptr, *seats = nullptr, *clips = nullptr;   // pick button, drop-down, rows (a box)
    bool playing = false, loop = true;
    guint tick = 0;
    gint64 start_us = 0;    // frame clock time the playback (re)started at
    gint64 last_us = 0;     // the last tick's
    double start_t = 0;     // the clip time then
    bool syncing = false;   // setting the controls: not the user's
    std::string seats_of;   // the vehicle `listed` is of
    std::vector<VehicleSeat> listed;
    std::vector<std::uint32_t> clip_rows;   // the clip of each row in `clips`
};

enum { PROP_0, PROP_PLAYING, PROP_LOOP, PROP_ROOT_MOTION, N_PROPS };
GParamSpec *props[N_PROPS];

}  // namespace

struct _Mc2vrAnimationPanel {
    GtkWidget parent_instance;
    PanelImpl *d;
};

static void animation_panel_component_init(Mc2vrComponentInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(Mc2vrAnimationPanel, mc2vr_animation_panel, GTK_TYPE_WIDGET,
                              G_IMPLEMENT_INTERFACE(MC2VR_TYPE_COMPONENT, animation_panel_component_init))

namespace {

std::shared_ptr<const mc2vr::assets::Animation> clip_of(PanelImpl &d)
{
    try {
        return d.doc->animation();
    } catch (const std::exception &) {
        return nullptr;
    }
}

// A stock clip's document id (its name, else 8 hex digits: the stock root's)
std::string clip_id(const Project &p, std::uint32_t hash)
{
    return p.stock_ref("animation", mc2vr::assets::hex8(hash)).id();
}

void message(Mc2vrAnimationPanel *self, const std::string &text)
{
    mc2vr_component_message(MC2VR_COMPONENT(self), text.c_str());
}

// "frame 12 / 30 · 0.400 / 1.000 s"
void show_position(PanelImpl &d)
{
    auto clip = clip_of(d);
    std::string text;
    if (clip) {
        char buf[96];
        int last = std::max(0, clip->frames() - 1);
        std::snprintf(buf, sizeof buf, "frame %d / %d · %.3f / %.3f s", int(std::lround(d.doc->time() * clip->fps())), last,
                      d.doc->time(), clip->duration());
        text = buf;
    }
    gtk_label_set_text(GTK_LABEL(d.position), text.c_str());
    d.syncing = true;
    gtk_range_set_value(GTK_RANGE(d.scale), d.doc->time());
    d.syncing = false;
}

void set_fact(PanelImpl &d, int row, const char *name, const std::string &value)
{
    GtkGrid *grid = GTK_GRID(d.facts);
    if (!gtk_grid_get_child_at(grid, 0, row)) {
        gtk_grid_attach(grid, g::label(name, "dim-label"), 0, row, 1, 1);
        GtkWidget *v = g::label("");
        gtk_label_set_selectable(GTK_LABEL(v), TRUE);
        gtk_label_set_wrap(GTK_LABEL(v), TRUE);
        gtk_widget_set_hexpand(v, TRUE);
        gtk_grid_attach(grid, v, 1, row, 1, 1);
    }
    gtk_label_set_text(GTK_LABEL(gtk_grid_get_child_at(grid, 1, row)), value.c_str());
}

// The clip's facts and the scrubber's range (content).
void show_clip(Mc2vrAnimationPanel *self)
{
    PanelImpl &d = *self->d;
    std::shared_ptr<const mc2vr::assets::Animation> clip;
    try {
        clip = d.doc->animation();
    } catch (const std::exception &e) {
        set_fact(d, 0, "Clip", e.what());
        return;
    }
    char buf[128];
    set_fact(d, 0, "Class", clip->kind_name());
    std::snprintf(buf, sizeof buf, "%d at %.4g fps", clip->frames(), clip->fps());
    set_fact(d, 1, "Frames", buf);
    std::snprintf(buf, sizeof buf, "%.4f s", clip->duration());
    set_fact(d, 2, "Duration", buf);
    // how many tracks bind to a node of the model shown
    std::set<std::uint32_t> nodes;
    auto v = d.doc->view();
    for (const auto &n : v->mesh->nodes)
        nodes.insert(n.hash);
    std::size_t bound = 0;
    for (std::uint32_t h : clip->bones())
        bound += nodes.count(h);
    std::snprintf(buf, sizeof buf, "%zu (%zu bound on %s)", clip->tracks(), bound, d.doc->skeleton().c_str());
    set_fact(d, 3, "Tracks", v->error.empty() ? buf : std::to_string(clip->tracks()));
    int root = clip->root_track();
    set_fact(d, 4, "Root motion",
             root < 0 || std::size_t(root) >= clip->tracks() ? std::string("none")
                                                              : d.doc->project().names().label(clip->bones()[std::size_t(root)]));
    double step = clip->fps() > 0 ? 1.0 / clip->fps() : 0.01;
    d.syncing = true;
    gtk_range_set_range(GTK_RANGE(d.scale), 0, std::max(clip->duration(), step));
    gtk_range_set_increments(GTK_RANGE(d.scale), step, step * 10);
    d.syncing = false;
}

// The model pick button and the seat preview's controls (content).
void show_setup(Mc2vrAnimationPanel *self)
{
    PanelImpl &d = *self->d;
    const Project &p = d.doc->project();
    std::uint32_t h = mc2vr::assets::hash_of(d.doc->skeleton());
    mc2vr_pick_button_set_value(MC2VR_PICK_BUTTON(d.skeleton), d.doc->skeleton().c_str(), mc2vr::assets::hex8(h).c_str(), FALSE);
    const std::optional<SeatRef> &seat = d.doc->seat();
    mc2vr_pick_button_set_value(MC2VR_PICK_BUTTON(d.vehicle), seat ? seat->vehicle.c_str() : "", "", !seat);
    mc2vr_pick_button_set_clear(MC2VR_PICK_BUTTON(d.vehicle), seat.has_value());
    std::string of = seat ? seat->vehicle : std::string();
    if (of != d.seats_of) {
        d.seats_of = of;
        d.listed.clear();
        if (seat)
            try {
                d.listed = p.vehicle_seats(seat->vehicle);
            } catch (const std::exception &e) {
                message(self, e.what());
            }
        std::vector<std::string> names;
        for (const VehicleSeat &s : d.listed)
            names.push_back(s.name);
        d.syncing = true;
        gtk_drop_down_set_model(GTK_DROP_DOWN(d.seats), g::string_list(names));
        d.syncing = false;
    }
    d.syncing = true;
    if (seat && seat->seat < d.listed.size())
        gtk_drop_down_set_selected(GTK_DROP_DOWN(d.seats), guint(seat->seat));
    d.syncing = false;
    gtk_widget_set_sensitive(d.seats, !d.listed.empty());
    // the seat's rider clips: a row each, the one shown marked
    while (GtkWidget *c = gtk_widget_get_first_child(d.clips))
        gtk_box_remove(GTK_BOX(d.clips), c);
    d.clip_rows.clear();
    if (!seat || seat->seat >= d.listed.size())
        return;
    std::uint32_t own = mc2vr::assets::hash_of(d.doc->stock() ? d.doc->stock()->name : std::string());
    for (const auto &[label, clip] : d.listed[seat->seat].clips) {
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        GtkWidget *name = g::label(label + (clip == own ? " (shown)" : ""), clip == own ? "heading" : "dim-label");
        gtk_widget_set_size_request(name, 110, -1);
        gtk_box_append(GTK_BOX(row), name);
        GtkWidget *pick = mc2vr_pick_button_new();
        const std::string *n = p.names().find(clip);
        mc2vr_pick_button_set_value(MC2VR_PICK_BUTTON(pick), n ? n->c_str() : "", mc2vr::assets::hex8(clip).c_str(), FALSE);
        mc2vr_pick_button_set_choosable(MC2VR_PICK_BUTTON(pick), FALSE, nullptr);
        mc2vr_pick_button_set_open(MC2VR_PICK_BUTTON(pick), clip != own, "Open this clip (in this seat)");
        gtk_widget_set_hexpand(pick, TRUE);
        g_object_set_data(G_OBJECT(pick), "index", GSIZE_TO_POINTER(d.clip_rows.size()));
        g_signal_connect_object(pick, "open", G_CALLBACK(+[](GtkWidget *b, Mc2vrAnimationPanel *self) {
            PanelImpl &d = *self->d;
            std::size_t i = GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(b), "index"));
            if (i < d.clip_rows.size())
                mc2vr_component_open_asset(MC2VR_COMPONENT(self), clip_id(d.doc->project(), d.clip_rows[i]).c_str());
        }), self, G_CONNECT_DEFAULT);
        gtk_box_append(GTK_BOX(row), pick);
        gtk_box_append(GTK_BOX(d.clips), row);
        d.clip_rows.push_back(clip);
    }
}

// ---- playback ----------------------------------------------------------------------------------

gboolean on_tick(GtkWidget *, GdkFrameClock *clock, gpointer data)
{
    auto *self = MC2VR_ANIMATION_PANEL(data);
    PanelImpl &d = *self->d;
    auto clip = clip_of(d);
    if (!clip) {
        g_object_set(self, "playing", FALSE, nullptr);
        return G_SOURCE_REMOVE;
    }
    gint64 now = gdk_frame_clock_get_frame_time(clock);
    if (!d.start_us || now - d.last_us > 250000) {   // started, or back from a hidden tab: go on from here
        d.start_us = now;
        d.start_t = d.doc->time();
    }
    d.last_us = now;
    double t = d.start_t + double(now - d.start_us) / 1e6, dur = clip->duration();
    if (t >= dur) {
        if (d.loop && dur > 0) {
            t = std::fmod(t, dur);
        } else {
            d.doc->set_time(dur);
            d.tick = 0;
            g_object_set(self, "playing", FALSE, nullptr);
            return G_SOURCE_REMOVE;
        }
    }
    d.doc->set_time(t);
    return G_SOURCE_CONTINUE;
}

void set_playing(Mc2vrAnimationPanel *self, bool on)
{
    PanelImpl &d = *self->d;
    if (on == d.playing)
        return;
    d.playing = on;
    if (on) {
        auto clip = clip_of(d);
        if (clip && !d.loop && d.doc->time() >= clip->duration())
            d.doc->set_time(0);   // from the start again
        d.start_t = d.doc->time();
        d.start_us = 0;
        if (!d.tick)
            d.tick = gtk_widget_add_tick_callback(GTK_WIDGET(self), on_tick, self, nullptr);
    } else if (d.tick) {
        gtk_widget_remove_tick_callback(GTK_WIDGET(self), d.tick);
        d.tick = 0;
    }
    gtk_button_set_icon_name(GTK_BUTTON(d.play), on ? "media-playback-pause-symbolic" : "media-playback-start-symbolic");
    g::set_icon_button_name(d.play, on ? "Pause (Space)" : "Play (Space)");
    g_object_notify_by_pspec(G_OBJECT(self), props[PROP_PLAYING]);
}

GtkWidget *section(const char *title)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_box_append(GTK_BOX(box), g::label(title, "heading"));
    return box;
}

}  // namespace

static void mc2vr_animation_panel_init(Mc2vrAnimationPanel *self)
{
    self->d = new PanelImpl;
    PanelImpl &d = *self->d;
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    g::set_margins(box, 8, 8, 8);

    GtkWidget *clip = section("Clip");
    d.facts = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(d.facts), 12);
    gtk_grid_set_row_spacing(GTK_GRID(d.facts), 2);
    gtk_box_append(GTK_BOX(clip), d.facts);
    gtk_box_append(GTK_BOX(box), clip);

    GtkWidget *model = section("Shown on");
    d.skeleton = mc2vr_pick_button_new();
    mc2vr_pick_button_set_choosable(MC2VR_PICK_BUTTON(d.skeleton), TRUE, "The model the clip poses (bound by bone hash)");
    g_signal_connect_object(d.skeleton, "choose", G_CALLBACK(+[](GtkWidget *, Mc2vrAnimationPanel *self) {
        GtkWidget *w = mc2vr_asset_picker_new(self->d->doc->project(), {{"model"}, ""}, "Show the clip on a model");
        g_signal_connect_object(w, "picked", G_CALLBACK(+[](GtkWidget *, gpointer entry, Mc2vrAnimationPanel *self) {
            self->d->doc->set_skeleton(static_cast<const BrowserEntry *>(entry)->name);
        }), self, G_CONNECT_DEFAULT);
        modal::present(GTK_WINDOW(w), GTK_WIDGET(self));
    }), self, G_CONNECT_DEFAULT);
    gtk_box_append(GTK_BOX(model), d.skeleton);
    gtk_box_append(GTK_BOX(box), model);

    GtkWidget *playback = section("Playback");
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    d.play = g::icon_button("media-playback-start-symbolic", "Play (Space)");
    gtk_actionable_set_action_name(GTK_ACTIONABLE(d.play), "animation.play");
    gtk_box_append(GTK_BOX(row), d.play);
    GtkWidget *loop = gtk_toggle_button_new();
    gtk_button_set_icon_name(GTK_BUTTON(loop), "media-playlist-repeat-symbolic");
    g::set_icon_button_name(loop, "Loop");
    gtk_actionable_set_action_name(GTK_ACTIONABLE(loop), "animation.loop");
    gtk_box_append(GTK_BOX(row), loop);
    GtkWidget *motion = gtk_toggle_button_new();
    gtk_button_set_icon_name(GTK_BUTTON(motion), "mark-location-symbolic");
    g::set_icon_button_name(motion, "Root motion: move the model by the root-motion track (else in place)");
    gtk_actionable_set_action_name(GTK_ACTIONABLE(motion), "animation.root-motion");
    gtk_box_append(GTK_BOX(row), motion);
    d.position = g::label("");
    gtk_widget_add_css_class(d.position, "numeric");
    gtk_box_append(GTK_BOX(row), d.position);
    gtk_box_append(GTK_BOX(playback), row);
    d.scale = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0, 1, 0.01);
    gtk_scale_set_draw_value(GTK_SCALE(d.scale), FALSE);
    gtk_widget_set_hexpand(d.scale, TRUE);
    g_signal_connect_object(d.scale, "value-changed", G_CALLBACK(+[](GtkRange *r, Mc2vrAnimationPanel *self) {
        PanelImpl &d = *self->d;
        if (d.syncing)
            return;
        d.doc->set_time(gtk_range_get_value(r));
        d.start_t = d.doc->time();   // playing on from here
        d.start_us = 0;
    }), self, G_CONNECT_DEFAULT);
    gtk_box_append(GTK_BOX(playback), d.scale);
    gtk_box_append(GTK_BOX(box), playback);

    GtkWidget *seat = section("Seat preview");
    GtkWidget *hint = g::label("The rider on a vehicle seat's hardpoint, in the vehicle's space (the clip moves the body "
                               "through Bone_Root). Node positions read in vehicle space.",
                               "dim-label");
    gtk_label_set_wrap(GTK_LABEL(hint), TRUE);
    gtk_box_append(GTK_BOX(seat), hint);
    d.vehicle = mc2vr_pick_button_new();
    mc2vr_pick_button_set_choosable(MC2VR_PICK_BUTTON(d.vehicle), TRUE, "A vehicle template to seat the rider in");
    g_signal_connect_object(d.vehicle, "choose", G_CALLBACK(+[](GtkWidget *, Mc2vrAnimationPanel *self) {
        GtkWidget *w = mc2vr_asset_picker_new(self->d->doc->project(), {{"template"}, "vehicles"}, "Seat the rider in a vehicle");
        g_signal_connect_object(w, "picked", G_CALLBACK(+[](GtkWidget *, gpointer entry, Mc2vrAnimationPanel *self) {
            try {
                Document *doc = self->d->doc;
                doc->set_seat(doc->project().driver_seat(static_cast<const BrowserEntry *>(entry)->name));
            } catch (const std::exception &e) {
                message(self, e.what());
            }
        }), self, G_CONNECT_DEFAULT);
        modal::present(GTK_WINDOW(w), GTK_WIDGET(self));
    }), self, G_CONNECT_DEFAULT);
    g_signal_connect_object(d.vehicle, "clear", G_CALLBACK(+[](GtkWidget *, Mc2vrAnimationPanel *self) {
        self->d->doc->set_seat(std::nullopt);
    }), self, G_CONNECT_DEFAULT);
    gtk_box_append(GTK_BOX(seat), d.vehicle);
    d.seats = gtk_drop_down_new(nullptr, nullptr);
    gtk_widget_set_tooltip_text(d.seats, "The seat (SeatLink row)");
    g_signal_connect_object(d.seats, "notify::selected", G_CALLBACK(+[](GtkDropDown *dd, GParamSpec *, Mc2vrAnimationPanel *self) {
        PanelImpl &d = *self->d;
        guint i = gtk_drop_down_get_selected(dd);
        if (d.syncing || !d.doc->seat() || i == GTK_INVALID_LIST_POSITION)
            return;
        d.doc->set_seat(SeatRef{d.doc->seat()->vehicle, i});
    }), self, G_CONNECT_DEFAULT);
    gtk_box_append(GTK_BOX(seat), d.seats);
    d.clips = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_box_append(GTK_BOX(seat), d.clips);
    gtk_box_append(GTK_BOX(box), seat);

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), box);
    g::set_child(GTK_WIDGET(self), scroll);
}

static void mc2vr_animation_panel_dispose(GObject *obj)
{
    auto *self = MC2VR_ANIMATION_PANEL(obj);
    if (self->d->tick) {
        gtk_widget_remove_tick_callback(GTK_WIDGET(self), self->d->tick);
        self->d->tick = 0;
    }
    g::clear_children(GTK_WIDGET(obj));
    G_OBJECT_CLASS(mc2vr_animation_panel_parent_class)->dispose(obj);
}

static void mc2vr_animation_panel_finalize(GObject *obj)
{
    delete MC2VR_ANIMATION_PANEL(obj)->d;
    G_OBJECT_CLASS(mc2vr_animation_panel_parent_class)->finalize(obj);
}

static void mc2vr_animation_panel_get_property(GObject *obj, guint id, GValue *value, GParamSpec *pspec)
{
    PanelImpl &d = *MC2VR_ANIMATION_PANEL(obj)->d;
    switch (id) {
    case PROP_PLAYING: g_value_set_boolean(value, d.playing); break;
    case PROP_LOOP: g_value_set_boolean(value, d.loop); break;
    case PROP_ROOT_MOTION: g_value_set_boolean(value, d.doc && d.doc->root_motion()); break;
    default: G_OBJECT_WARN_INVALID_PROPERTY_ID(obj, id, pspec);
    }
}

static void mc2vr_animation_panel_set_property(GObject *obj, guint id, const GValue *value, GParamSpec *pspec)
{
    auto *self = MC2VR_ANIMATION_PANEL(obj);
    switch (id) {
    case PROP_PLAYING: set_playing(self, g_value_get_boolean(value)); break;
    case PROP_LOOP:
        if (self->d->loop != bool(g_value_get_boolean(value))) {
            self->d->loop = g_value_get_boolean(value);
            g_object_notify_by_pspec(obj, pspec);
        }
        break;
    case PROP_ROOT_MOTION:
        if (self->d->doc && self->d->doc->root_motion() != bool(g_value_get_boolean(value))) {
            self->d->doc->set_root_motion(g_value_get_boolean(value));
            g_object_notify_by_pspec(obj, pspec);
        }
        break;
    default: G_OBJECT_WARN_INVALID_PROPERTY_ID(obj, id, pspec);
    }
}

static void mc2vr_animation_panel_class_init(Mc2vrAnimationPanelClass *klass)
{
    GObjectClass *oc = G_OBJECT_CLASS(klass);
    GtkWidgetClass *wc = GTK_WIDGET_CLASS(klass);
    oc->dispose = mc2vr_animation_panel_dispose;
    oc->finalize = mc2vr_animation_panel_finalize;
    oc->get_property = mc2vr_animation_panel_get_property;
    oc->set_property = mc2vr_animation_panel_set_property;
    props[PROP_PLAYING] = g_param_spec_boolean("playing", nullptr, nullptr, FALSE,
                                               GParamFlags(G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS));
    props[PROP_LOOP] = g_param_spec_boolean("loop", nullptr, nullptr, TRUE,
                                            GParamFlags(G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS));
    props[PROP_ROOT_MOTION] = g_param_spec_boolean("root-motion", nullptr, nullptr, FALSE,
                                                   GParamFlags(G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS));
    g_object_class_install_properties(oc, N_PROPS, props);
    gtk_widget_class_install_property_action(wc, "animation.play", "playing");
    gtk_widget_class_install_property_action(wc, "animation.loop", "loop");
    gtk_widget_class_install_property_action(wc, "animation.root-motion", "root-motion");
    gtk_widget_class_add_binding_action(wc, GDK_KEY_space, GdkModifierType(0), "animation.play", nullptr);
    gtk_widget_class_set_layout_manager_type(wc, GTK_TYPE_BIN_LAYOUT);
    gtk_widget_class_set_css_name(wc, "mc2vr-animation-panel");
}

// Content: the clip, the model and the seat (a View change rebuilds them). Preview: the time.
static void animation_panel_refresh(Mc2vrComponent *component, Mc2vrChange change)
{
    auto *self = MC2VR_ANIMATION_PANEL(component);
    if (change & MC2VR_CHANGE_CONTENT) {
        show_clip(self);
        show_setup(self);
    }
    if (change & (MC2VR_CHANGE_CONTENT | MC2VR_CHANGE_PREVIEW))
        show_position(*self->d);
}

static void animation_panel_component_init(Mc2vrComponentInterface *iface)
{
    iface->refresh = animation_panel_refresh;
}

GtkWidget *mc2vr_animation_panel_new(Document *doc)
{
    auto *self = MC2VR_ANIMATION_PANEL(g_object_new(MC2VR_TYPE_ANIMATION_PANEL, nullptr));
    self->d->doc = doc;
    animation_panel_refresh(MC2VR_COMPONENT(self), MC2VR_CHANGE_CONTENT);
    return GTK_WIDGET(self);
}
