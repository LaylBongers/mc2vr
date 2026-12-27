#include "editor/app/outline_item.hpp"

using namespace mc2vr::editor;

namespace {

enum { PROP_0, PROP_KEY, PROP_LABEL, PROP_DETAIL, PROP_ICON_NAME, PROP_SOURCE, PROP_ORIGIN, PROP_MARKER, PROP_MARKER_TOOLTIP, N_PROPS };
GParamSpec *props[N_PROPS];

}  // namespace

struct _Mc2vrOutlineItem {
    GObject parent_instance;
    OutlineEntry *entry;   // children kept in `children` (the entry's own list stays empty)
    GListStore *children;
};

G_DEFINE_FINAL_TYPE(Mc2vrOutlineItem, mc2vr_outline_item, G_TYPE_OBJECT)

static void mc2vr_outline_item_init(Mc2vrOutlineItem *self)
{
    self->entry = new OutlineEntry;
}

static void mc2vr_outline_item_dispose(GObject *obj)
{
    g_clear_object(&MC2VR_OUTLINE_ITEM(obj)->children);
    G_OBJECT_CLASS(mc2vr_outline_item_parent_class)->dispose(obj);
}

static void mc2vr_outline_item_finalize(GObject *obj)
{
    delete MC2VR_OUTLINE_ITEM(obj)->entry;
    G_OBJECT_CLASS(mc2vr_outline_item_parent_class)->finalize(obj);
}

static void mc2vr_outline_item_get_property(GObject *obj, guint id, GValue *value, GParamSpec *spec)
{
    const OutlineEntry &e = *MC2VR_OUTLINE_ITEM(obj)->entry;
    switch (id) {
    case PROP_KEY: g_value_set_string(value, e.key.c_str()); break;
    case PROP_LABEL: g_value_set_string(value, e.label.c_str()); break;
    case PROP_DETAIL: g_value_set_string(value, e.detail.c_str()); break;
    case PROP_ICON_NAME: g_value_set_string(value, e.icon.c_str()); break;
    case PROP_SOURCE: g_value_set_string(value, e.source.c_str()); break;
    case PROP_ORIGIN: g_value_set_int(value, int(e.origin)); break;
    case PROP_MARKER: g_value_set_string(value, e.marker.c_str()); break;
    case PROP_MARKER_TOOLTIP: g_value_set_string(value, e.marker_tooltip.c_str()); break;
    default: G_OBJECT_WARN_INVALID_PROPERTY_ID(obj, id, spec);
    }
}

static void mc2vr_outline_item_class_init(Mc2vrOutlineItemClass *klass)
{
    GObjectClass *oc = G_OBJECT_CLASS(klass);
    oc->dispose = mc2vr_outline_item_dispose;
    oc->finalize = mc2vr_outline_item_finalize;
    oc->get_property = mc2vr_outline_item_get_property;
    auto ro = GParamFlags(G_PARAM_READABLE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);
    props[PROP_KEY] = g_param_spec_string("key", nullptr, "The entry's key (the selection)", nullptr, ro);
    props[PROP_LABEL] = g_param_spec_string("label", nullptr, "What the row shows", nullptr, ro);
    props[PROP_DETAIL] = g_param_spec_string("detail", nullptr, "A dim note after the label", nullptr, ro);
    props[PROP_ICON_NAME] = g_param_spec_string("icon-name", nullptr, "A symbolic icon", nullptr, ro);
    props[PROP_SOURCE] = g_param_spec_string("source", nullptr, "The layer it comes from", nullptr, ro);
    props[PROP_ORIGIN] = g_param_spec_int("origin", nullptr, "Where it comes from (Origin)", 0, 3, 0, ro);
    props[PROP_MARKER] = g_param_spec_string("marker", nullptr, "A symbolic icon after the label", nullptr, ro);
    props[PROP_MARKER_TOOLTIP] = g_param_spec_string("marker-tooltip", nullptr, "What the marker marks", nullptr, ro);
    g_object_class_install_properties(oc, N_PROPS, props);
}

Mc2vrOutlineItem *mc2vr_outline_item_new(const OutlineEntry &entry)
{
    auto *self = MC2VR_OUTLINE_ITEM(g_object_new(MC2VR_TYPE_OUTLINE_ITEM, nullptr));
    *self->entry = entry;
    self->entry->children.clear();
    if (!entry.children.empty()) {
        self->children = g_list_store_new(MC2VR_TYPE_OUTLINE_ITEM);
        for (const OutlineEntry &c : entry.children) {
            Mc2vrOutlineItem *it = mc2vr_outline_item_new(c);
            g_list_store_append(self->children, it);
            g_object_unref(it);
        }
    }
    return self;
}

void mc2vr_outline_item_update(Mc2vrOutlineItem *self, const OutlineEntry &entry)
{
    OutlineEntry &e = *self->entry;
    g_return_if_fail(e.key == entry.key);
    GObject *obj = G_OBJECT(self);
    g_object_freeze_notify(obj);
    auto set = [&](auto &field, const auto &v, int prop) {
        if (field != v) {
            field = v;
            g_object_notify_by_pspec(obj, props[prop]);
        }
    };
    set(e.label, entry.label, PROP_LABEL);
    set(e.detail, entry.detail, PROP_DETAIL);
    set(e.icon, entry.icon, PROP_ICON_NAME);
    set(e.source, entry.source, PROP_SOURCE);
    set(e.origin, entry.origin, PROP_ORIGIN);
    set(e.marker, entry.marker, PROP_MARKER);
    set(e.marker_tooltip, entry.marker_tooltip, PROP_MARKER_TOOLTIP);
    if (self->children)
        for (guint i = 0; i < entry.children.size() && i < g_list_model_get_n_items(G_LIST_MODEL(self->children)); i++) {
            auto *c = MC2VR_OUTLINE_ITEM(g_list_model_get_item(G_LIST_MODEL(self->children), i));
            mc2vr_outline_item_update(c, entry.children[i]);
            g_object_unref(c);
        }
    g_object_thaw_notify(obj);
}

const OutlineEntry &mc2vr_outline_item_get_entry(Mc2vrOutlineItem *self)
{
    return *self->entry;
}

GListStore *mc2vr_outline_item_get_children(Mc2vrOutlineItem *self)
{
    return self->children;
}
