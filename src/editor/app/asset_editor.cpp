#include "editor/app/asset_editor.hpp"

#include <string>
#include <vector>

#include "editor/app/gobject_util.hpp"
#include "editor/app/host_picker.hpp"
#include "editor/app/raw_view.hpp"
#include "editor/app/viewport.hpp"

using namespace mc2vr::editor;
namespace g = mc2vr::editor::gobj;

namespace {

struct EditorImpl {
    Document *doc = nullptr;
    GtkWidget *viewport = nullptr;
    std::vector<GtkWidget *> components;   // in the content (owned by it)
    GtkWidget *box = nullptr, *bar = nullptr, *content = nullptr;   // toolbar + content
    GtkWidget *stock_box = nullptr;   // the toolbar's read-only note + Create / Open override (a stock document)
    GtkWidget *override_button = nullptr;
    GtkWidget *raw = nullptr, *raw_button = nullptr, *stack = nullptr;   // the Raw view; main | raw
    bool show_raw = false;
    std::string file, kind, name, title;   // name: Document::title
    bool dirty = false, editable = true;
    guint idle = 0;
    guint owed = 0;   // Mc2vrChange flags not shown yet (unmapped, or the idle pending)
};

enum { PROP_0, PROP_DOCUMENT, PROP_FILE, PROP_KIND, PROP_TITLE, PROP_DIRTY, PROP_SHOW_RAW, N_PROPS };
GParamSpec *props[N_PROPS];
guint message_signal, open_asset_signal;

}  // namespace

struct Mc2vrAssetEditorPrivate {
    EditorImpl *d;
};

G_DEFINE_TYPE_WITH_PRIVATE(Mc2vrAssetEditor, mc2vr_asset_editor, GTK_TYPE_WIDGET)

static EditorImpl &impl(Mc2vrAssetEditor *self)
{
    return *static_cast<Mc2vrAssetEditorPrivate *>(mc2vr_asset_editor_get_instance_private(self))->d;
}

namespace {

std::string title_of(const EditorImpl &d)
{
    return (d.dirty ? "*" : "") + d.name + (d.editable ? "" : " (stock)");
}

// "title" / "dirty" follow the document.
void update_state(Mc2vrAssetEditor *self)
{
    EditorImpl &d = impl(self);
    bool dirty = d.doc && d.doc->dirty();
    if (dirty != d.dirty) {
        d.dirty = dirty;
        g_object_notify_by_pspec(G_OBJECT(self), props[PROP_DIRTY]);
    }
    gtk_widget_action_set_enabled(GTK_WIDGET(self), "editor.save", dirty);
    gtk_widget_action_set_enabled(GTK_WIDGET(self), "editor.revert", dirty);
    gtk_widget_action_set_enabled(GTK_WIDGET(self), "editor.undo", d.doc && d.doc->can_undo());
    gtk_widget_action_set_enabled(GTK_WIDGET(self), "editor.redo", d.doc && d.doc->can_redo());
    if (d.doc && d.doc->overridable()) {
        const char *label = d.doc->override_file().empty() ? "Create override" : "Open override";
        if (g_strcmp0(gtk_button_get_label(GTK_BUTTON(d.override_button)), label) != 0)
            gtk_button_set_label(GTK_BUTTON(d.override_button), label);
    }
    std::string t = title_of(d);
    if (t != d.title) {
        d.title = t;
        g_object_notify_by_pspec(G_OBJECT(self), props[PROP_TITLE]);
    }
}

// Runs what is owed on idle (coalescing a burst: a spin drag), if mapped (else on map).
void schedule(Mc2vrAssetEditor *self)
{
    EditorImpl &d = impl(self);
    if (d.idle || !d.doc || !gtk_widget_get_mapped(GTK_WIDGET(self)))
        return;
    d.idle = g_idle_add(+[](gpointer p) -> gboolean {
        auto *self = MC2VR_ASSET_EDITOR(p);
        EditorImpl &d = impl(self);
        d.idle = 0;
        auto change = Mc2vrChange(d.owed);
        d.owed = 0;
        if (!d.doc)
            return G_SOURCE_REMOVE;
        if (auto refresh = MC2VR_ASSET_EDITOR_GET_CLASS(self)->refresh)
            refresh(self, change);
        update_state(self);
        return G_SOURCE_REMOVE;
    }, self);
}

GtkWidget *tool_button(const char *label, const char *action, const char *tip)
{
    GtkWidget *b = gtk_button_new_with_label(label);
    gtk_button_set_has_frame(GTK_BUTTON(b), FALSE);
    gtk_actionable_set_action_name(GTK_ACTIONABLE(b), action);
    gtk_widget_set_tooltip_text(b, tip);
    return b;
}

void action_save(GtkWidget *widget, const char *, GVariant *)
{
    auto *self = MC2VR_ASSET_EDITOR(widget);
    GError *err = nullptr;
    if (mc2vr_asset_editor_save(self, &err)) {
        mc2vr_asset_editor_message(self, ("saved " + impl(self).file).c_str());
    } else {
        mc2vr_asset_editor_message(self, (std::string("not saved: ") + (err ? err->message : "?")).c_str());
        g_clear_error(&err);
    }
}

void action_revert(GtkWidget *widget, const char *, GVariant *)
{
    auto *self = MC2VR_ASSET_EDITOR(widget);
    GtkAlertDialog *dlg = gtk_alert_dialog_new("Revert %s?", impl(self).file.c_str());
    gtk_alert_dialog_set_detail(dlg, "Unsaved edits are lost.");
    const char *buttons[] = {"Cancel", "Revert", nullptr};
    gtk_alert_dialog_set_buttons(dlg, buttons);
    gtk_alert_dialog_set_cancel_button(dlg, 0);
    gtk_alert_dialog_set_default_button(dlg, 0);
    auto *root = GTK_WINDOW(gtk_widget_get_root(widget));
    gtk_alert_dialog_choose(dlg, root, nullptr, +[](GObject *src, GAsyncResult *res, gpointer p) {
        auto *self = MC2VR_ASSET_EDITOR(p);
        if (gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(src), res, nullptr) == 1 && impl(self).doc) {
            mc2vr_asset_editor_revert(self);
            mc2vr_asset_editor_message(self, ("reverted " + impl(self).file).c_str());
        }
        g_object_unref(self);
    }, g_object_ref(self));
    g_object_unref(dlg);
}

void action_undo(GtkWidget *widget, const char *, GVariant *)
{
    auto *self = MC2VR_ASSET_EDITOR(widget);
    mc2vr_asset_editor_commit(self);
    if (Document *doc = impl(self).doc)
        doc->undo();
}

void action_redo(GtkWidget *widget, const char *, GVariant *)
{
    auto *self = MC2VR_ASSET_EDITOR(widget);
    mc2vr_asset_editor_commit(self);
    if (Document *doc = impl(self).doc)
        doc->redo();
}

// a stock document: our override of it (created if there is none), opened by the window
void action_override(GtkWidget *widget, const char *, GVariant *)
{
    auto *self = MC2VR_ASSET_EDITOR(widget);
    Document *doc = impl(self).doc;
    if (!doc)
        return;
    std::string file;
    try {
        file = doc->create_override();
    } catch (const std::exception &e) {
        mc2vr_asset_editor_message(self, (std::string("no override: ") + e.what()).c_str());
        return;
    }
    g_signal_emit(self, open_asset_signal, 0, file.c_str());
}

void action_frame(GtkWidget *widget, const char *, GVariant *)
{
    mc2vr_asset_editor_frame(MC2VR_ASSET_EDITOR(widget));
}

}  // namespace

static void mc2vr_asset_editor_init(Mc2vrAssetEditor *self)
{
    auto *d = new EditorImpl;
    static_cast<Mc2vrAssetEditorPrivate *>(mc2vr_asset_editor_get_instance_private(self))->d = d;
    // the toolbar over the content (the subclass's, set in build)
    GtkWidget *bar = d->bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
    gtk_widget_add_css_class(bar, "toolbar");
    gtk_box_append(GTK_BOX(bar), tool_button("Save", "editor.save", "Save (Ctrl+S)"));
    gtk_box_append(GTK_BOX(bar), tool_button("Revert", "editor.revert", "Back to this file on disk"));
    gtk_box_append(GTK_BOX(bar), gtk_separator_new(GTK_ORIENTATION_VERTICAL));
    gtk_box_append(GTK_BOX(bar), tool_button("Undo", "editor.undo", "Undo (Ctrl+Z)"));
    gtk_box_append(GTK_BOX(bar), tool_button("Redo", "editor.redo", "Redo (Ctrl+Shift+Z, Ctrl+Y)"));
    d->stock_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_append(GTK_BOX(d->stock_box), gtk_separator_new(GTK_ORIENTATION_VERTICAL));
    gtk_box_append(GTK_BOX(d->stock_box), gtk_image_new_from_icon_name("changes-prevent-symbolic"));
    GtkWidget *over = d->override_button = gtk_button_new_with_label("Create override");
    gtk_actionable_set_action_name(GTK_ACTIONABLE(over), "editor.override");
    gtk_widget_set_tooltip_text(over, "Create (or open) our override to edit");
    gtk_widget_add_css_class(over, "suggested-action");
    gtk_box_append(GTK_BOX(d->stock_box), over);
    gtk_widget_set_visible(d->stock_box, FALSE);
    gtk_box_append(GTK_BOX(bar), d->stock_box);
    GtkWidget *spacer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_hexpand(spacer, TRUE);
    gtk_box_append(GTK_BOX(bar), spacer);
    d->raw_button = gtk_toggle_button_new_with_label("Raw");
    gtk_button_set_has_frame(GTK_BUTTON(d->raw_button), FALSE);
    gtk_actionable_set_action_name(GTK_ACTIONABLE(d->raw_button), "editor.show-raw");
    gtk_widget_set_tooltip_text(d->raw_button, "Resolved keys with provenance");
    gtk_widget_set_visible(d->raw_button, FALSE);
    gtk_box_append(GTK_BOX(bar), d->raw_button);
    d->box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_append(GTK_BOX(d->box), bar);
    gtk_box_append(GTK_BOX(d->box), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
    g::set_child(GTK_WIDGET(self), d->box);
}

static void mc2vr_asset_editor_constructed(GObject *obj)
{
    G_OBJECT_CLASS(mc2vr_asset_editor_parent_class)->constructed(obj);
    auto *self = MC2VR_ASSET_EDITOR(obj);
    EditorImpl &d = impl(self);
    if (!d.doc)
        g_error("Mc2vrAssetEditor needs a document");
    d.file = d.doc->file();
    d.kind = d.doc->kind();
    d.editable = d.doc->editable();
    d.name = d.doc->title();
    d.title = title_of(d);
    gtk_widget_set_visible(d.stock_box, !d.editable);
    gtk_widget_set_visible(d.override_button, d.doc->overridable());
    gtk_widget_action_set_enabled(GTK_WIDGET(self), "editor.override", d.doc->overridable());
    if (auto build = MC2VR_ASSET_EDITOR_GET_CLASS(self)->build)
        build(self);
    // a fragment's preview host: what the main page and the Raw view resolve on
    if (d.doc->fragment()) {
        GtkWidget *sep = gtk_separator_new(GTK_ORIENTATION_VERTICAL), *host = mc2vr_host_picker_new(d.doc);
        gtk_box_insert_child_after(GTK_BOX(d.bar), sep, d.stock_box);
        gtk_box_insert_child_after(GTK_BOX(d.bar), host, sep);
        mc2vr_asset_editor_add_component(self, host);
    }
    // the Raw view: a page beside the editor's content (the toolbar's Raw), else the content
    d.raw = mc2vr_raw_view_new(d.doc);
    for (auto set : {gtk_widget_set_margin_start, gtk_widget_set_margin_end, gtk_widget_set_margin_top})
        set(d.raw, 8);
    gtk_widget_set_vexpand(d.raw, TRUE);
    mc2vr_asset_editor_add_component(self, d.raw);
    GtkWidget *content = d.raw;
    if (d.content) {
        content = d.stack = gtk_stack_new();
        gtk_stack_add_named(GTK_STACK(d.stack), d.content, "main");
        gtk_stack_add_named(GTK_STACK(d.stack), d.raw, "raw");
        gtk_stack_set_visible_child_name(GTK_STACK(d.stack), d.show_raw ? "raw" : "main");
        gtk_widget_set_visible(d.raw_button, TRUE);
    }
    gtk_widget_set_vexpand(content, TRUE);
    gtk_box_append(GTK_BOX(d.box), content);
    gtk_widget_action_set_enabled(GTK_WIDGET(self), "editor.frame", d.viewport != nullptr);
    update_state(self);
}

static void mc2vr_asset_editor_dispose(GObject *obj)
{
    EditorImpl &d = impl(MC2VR_ASSET_EDITOR(obj));
    if (d.idle) {
        g_source_remove(d.idle);
        d.idle = 0;
    }
    d.viewport = d.box = d.bar = d.content = d.stock_box = d.override_button = nullptr;
    d.raw = d.raw_button = d.stack = nullptr;
    d.components.clear();
    g::clear_children(GTK_WIDGET(obj));
    G_OBJECT_CLASS(mc2vr_asset_editor_parent_class)->dispose(obj);
}

static void mc2vr_asset_editor_finalize(GObject *obj)
{
    delete &impl(MC2VR_ASSET_EDITOR(obj));
    G_OBJECT_CLASS(mc2vr_asset_editor_parent_class)->finalize(obj);
}

static void mc2vr_asset_editor_set_property(GObject *obj, guint id, const GValue *value, GParamSpec *spec)
{
    EditorImpl &d = impl(MC2VR_ASSET_EDITOR(obj));
    if (id == PROP_DOCUMENT) {
        d.doc = static_cast<Document *>(g_value_get_pointer(value));
    } else if (id == PROP_SHOW_RAW) {
        bool on = g_value_get_boolean(value);
        if (on == d.show_raw)
            return;
        d.show_raw = on;
        if (d.stack)
            gtk_stack_set_visible_child_name(GTK_STACK(d.stack), on ? "raw" : "main");
        g_object_notify_by_pspec(obj, props[PROP_SHOW_RAW]);
    } else
        G_OBJECT_WARN_INVALID_PROPERTY_ID(obj, id, spec);
}

static void mc2vr_asset_editor_get_property(GObject *obj, guint id, GValue *value, GParamSpec *spec)
{
    EditorImpl &d = impl(MC2VR_ASSET_EDITOR(obj));
    switch (id) {
    case PROP_DOCUMENT: g_value_set_pointer(value, d.doc); break;
    case PROP_FILE: g_value_set_string(value, d.file.c_str()); break;
    case PROP_KIND: g_value_set_string(value, d.kind.c_str()); break;
    case PROP_TITLE: g_value_set_string(value, d.title.c_str()); break;
    case PROP_DIRTY: g_value_set_boolean(value, d.dirty); break;
    case PROP_SHOW_RAW: g_value_set_boolean(value, d.show_raw); break;
    default: G_OBJECT_WARN_INVALID_PROPERTY_ID(obj, id, spec);
    }
}

static gboolean default_save(Mc2vrAssetEditor *self, GError **error)
{
    try {
        impl(self).doc->save();
    } catch (const std::exception &e) {
        g_set_error_literal(error, G_FILE_ERROR, G_FILE_ERROR_FAILED, e.what());
        return FALSE;
    }
    return TRUE;
}

static void default_revert(Mc2vrAssetEditor *self)
{
    impl(self).doc->revert();
}

static void default_refresh(Mc2vrAssetEditor *self, Mc2vrChange change)
{
    for (GtkWidget *c : impl(self).components)
        mc2vr_component_refresh(MC2VR_COMPONENT(c), change);
}

static void mc2vr_asset_editor_map(GtkWidget *widget)
{
    GTK_WIDGET_CLASS(mc2vr_asset_editor_parent_class)->map(widget);
    auto *self = MC2VR_ASSET_EDITOR(widget);
    if (impl(self).owed)
        schedule(self);   // a tab shown: catch up
}

static void default_frame(Mc2vrAssetEditor *self)
{
    if (GtkWidget *vp = impl(self).viewport)
        mc2vr_viewport_frame(MC2VR_VIEWPORT(vp));
}

static void mc2vr_asset_editor_class_init(Mc2vrAssetEditorClass *klass)
{
    GObjectClass *oc = G_OBJECT_CLASS(klass);
    oc->constructed = mc2vr_asset_editor_constructed;
    oc->dispose = mc2vr_asset_editor_dispose;
    oc->finalize = mc2vr_asset_editor_finalize;
    oc->set_property = mc2vr_asset_editor_set_property;
    oc->get_property = mc2vr_asset_editor_get_property;
    GTK_WIDGET_CLASS(klass)->map = mc2vr_asset_editor_map;
    klass->refresh = default_refresh;
    klass->save = default_save;
    klass->revert = default_revert;
    klass->frame = default_frame;
    GtkWidgetClass *wc = GTK_WIDGET_CLASS(klass);
    gtk_widget_class_install_action(wc, "editor.save", nullptr, action_save);
    gtk_widget_class_install_action(wc, "editor.revert", nullptr, action_revert);
    gtk_widget_class_install_action(wc, "editor.undo", nullptr, action_undo);
    gtk_widget_class_install_action(wc, "editor.redo", nullptr, action_redo);
    gtk_widget_class_install_action(wc, "editor.frame", nullptr, action_frame);
    gtk_widget_class_install_action(wc, "editor.override", nullptr, action_override);
    auto ro = GParamFlags(G_PARAM_READABLE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);
    props[PROP_DOCUMENT] = g_param_spec_pointer("document", nullptr, "The open asset file (mc2vr::editor::Document)",
                                                GParamFlags(G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY | G_PARAM_STATIC_STRINGS));
    props[PROP_FILE] = g_param_spec_string("file", nullptr, "The asset file (relative to the asset dir)", nullptr, ro);
    props[PROP_KIND] = g_param_spec_string("kind", nullptr, "The asset kind", nullptr, ro);
    props[PROP_TITLE] = g_param_spec_string("title", nullptr, "The tab label (\"*\" when dirty, \" (stock)\" read-only)", nullptr, ro);
    props[PROP_DIRTY] = g_param_spec_boolean("dirty", nullptr, "Unsaved edits in the file's layer", FALSE, ro);
    props[PROP_SHOW_RAW] = g_param_spec_boolean("show-raw", nullptr, "The Raw view shown instead of the editor's content", FALSE,
                                                GParamFlags(G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY));
    g_object_class_install_properties(oc, N_PROPS, props);
    gtk_widget_class_install_property_action(wc, "editor.show-raw", "show-raw");
    message_signal = g::add_message_signal(MC2VR_TYPE_ASSET_EDITOR);
    open_asset_signal = g_signal_new("open-asset", MC2VR_TYPE_ASSET_EDITOR, G_SIGNAL_RUN_LAST, 0, nullptr, nullptr,
                                     nullptr, G_TYPE_NONE, 1, G_TYPE_STRING);
    gtk_widget_class_set_layout_manager_type(GTK_WIDGET_CLASS(klass), GTK_TYPE_BIN_LAYOUT);
    gtk_widget_class_set_css_name(GTK_WIDGET_CLASS(klass), "mc2vr-asset-editor");
}

GtkWidget *mc2vr_asset_editor_new(GType type, Document *doc)
{
    g_return_val_if_fail(g_type_is_a(type, MC2VR_TYPE_ASSET_EDITOR), nullptr);
    return GTK_WIDGET(g_object_new(type, "document", doc, nullptr));
}

Document *mc2vr_asset_editor_get_document(Mc2vrAssetEditor *self)
{
    return impl(self).doc;
}

const char *mc2vr_asset_editor_get_file(Mc2vrAssetEditor *self)
{
    return impl(self).file.c_str();
}

gboolean mc2vr_asset_editor_get_dirty(Mc2vrAssetEditor *self)
{
    return impl(self).dirty;
}

GtkWidget *mc2vr_asset_editor_get_viewport(Mc2vrAssetEditor *self)
{
    return impl(self).viewport;
}

void mc2vr_asset_editor_changed(Mc2vrAssetEditor *self, Mc2vrChange change)
{
    if (!impl(self).doc)
        return;
    update_state(self);   // the tab's "*", the actions at once
    impl(self).owed |= change;
    schedule(self);
}

gboolean mc2vr_asset_editor_save(Mc2vrAssetEditor *self, GError **error)
{
    if (!impl(self).doc) {
        g_set_error_literal(error, G_FILE_ERROR, G_FILE_ERROR_FAILED, "the editor is closed");
        return FALSE;
    }
    mc2vr_asset_editor_commit(self);
    gboolean ok = MC2VR_ASSET_EDITOR_GET_CLASS(self)->save(self, error);
    update_state(self);
    return ok;
}

void mc2vr_asset_editor_revert(Mc2vrAssetEditor *self)
{
    if (!impl(self).doc)
        return;
    MC2VR_ASSET_EDITOR_GET_CLASS(self)->revert(self);
    update_state(self);
}

void mc2vr_asset_editor_frame(Mc2vrAssetEditor *self)
{
    if (impl(self).doc)
        MC2VR_ASSET_EDITOR_GET_CLASS(self)->frame(self);
}

void mc2vr_asset_editor_commit(Mc2vrAssetEditor *self)
{
    // a copy: a commit's notification may not change the list, but stay safe
    std::vector<GtkWidget *> comps = impl(self).components;
    for (GtkWidget *c : comps)
        mc2vr_component_commit(MC2VR_COMPONENT(c));
}

void mc2vr_asset_editor_close(Mc2vrAssetEditor *self)
{
    EditorImpl &d = impl(self);
    // the components (their timers / GL go with them) hold the document: drop them first (a
    // component may still commit on its way out: the refresh that schedules is cancelled after)
    d.viewport = d.box = d.bar = d.content = nullptr;
    d.raw = d.raw_button = d.stack = nullptr;
    d.components.clear();
    g::clear_children(GTK_WIDGET(self));
    if (d.idle) {
        g_source_remove(d.idle);
        d.idle = 0;
    }
    d.owed = 0;
    d.doc = nullptr;
    for (const char *a : {"editor.save", "editor.revert", "editor.undo", "editor.redo", "editor.frame"})
        gtk_widget_action_set_enabled(GTK_WIDGET(self), a, FALSE);
}

void mc2vr_asset_editor_set_content(Mc2vrAssetEditor *self, GtkWidget *content)
{
    // placed after build, with the Raw view (constructed)
    EditorImpl &d = impl(self);
    g_return_if_fail(d.content == nullptr && d.raw == nullptr);
    d.content = content;
}

void mc2vr_asset_editor_add_component(Mc2vrAssetEditor *self, GtkWidget *component)
{
    g_return_if_fail(MC2VR_IS_COMPONENT(component));
    impl(self).components.push_back(component);
    g::relay_messages(component, GTK_WIDGET(self));
    g_signal_connect_object(component, "open-asset", G_CALLBACK(+[](GtkWidget *, const char *id, gpointer ed) {
        g_signal_emit(ed, open_asset_signal, 0, id);
    }), self, G_CONNECT_DEFAULT);
}

void mc2vr_asset_editor_set_viewport(Mc2vrAssetEditor *self, GtkWidget *viewport)
{
    impl(self).viewport = viewport;
    mc2vr_asset_editor_add_component(self, viewport);
}

void mc2vr_asset_editor_message(Mc2vrAssetEditor *self, const char *text)
{
    g_signal_emit(self, message_signal, 0, text);
}
