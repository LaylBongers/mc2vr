#include "editor/app/property_item.hpp"

using namespace mc2vr::editor;

namespace {

enum {
    PROP_0,
    PROP_KEY,
    PROP_NAME,
    PROP_VALUE,
    PROP_ORIGIN,
    PROP_SOURCE,
    PROP_EDITABLE,
    PROP_IS_TABLE,
    PROP_IS_ROWS,
    PROP_OVERRIDDEN,
    N_PROPS
};
GParamSpec *props[N_PROPS];

}  // namespace

struct _Mc2vrPropertyItem {
    GObject parent_instance;
    PropertyRow *row;
    std::string *key;
    GListStore *children;
};

G_DEFINE_FINAL_TYPE(Mc2vrPropertyItem, mc2vr_property_item, G_TYPE_OBJECT)

static void mc2vr_property_item_init(Mc2vrPropertyItem *self)
{
    self->row = new PropertyRow;
    self->key = new std::string;
}

static void mc2vr_property_item_dispose(GObject *obj)
{
    g_clear_object(&MC2VR_PROPERTY_ITEM(obj)->children);
    G_OBJECT_CLASS(mc2vr_property_item_parent_class)->dispose(obj);
}

static void mc2vr_property_item_finalize(GObject *obj)
{
    auto *self = MC2VR_PROPERTY_ITEM(obj);
    delete self->row;
    delete self->key;
    G_OBJECT_CLASS(mc2vr_property_item_parent_class)->finalize(obj);
}

static void mc2vr_property_item_get_property(GObject *obj, guint id, GValue *value, GParamSpec *spec)
{
    auto *self = MC2VR_PROPERTY_ITEM(obj);
    const PropertyRow &r = *self->row;
    switch (id) {
    case PROP_KEY: g_value_set_string(value, self->key->c_str()); break;
    case PROP_NAME: g_value_set_string(value, r.name.c_str()); break;
    case PROP_VALUE: g_value_set_string(value, r.value.c_str()); break;
    case PROP_ORIGIN: g_value_set_int(value, int(r.origin)); break;
    case PROP_SOURCE: g_value_set_string(value, r.source.c_str()); break;
    case PROP_EDITABLE: g_value_set_boolean(value, r.editable); break;
    case PROP_IS_TABLE: g_value_set_boolean(value, r.table); break;
    case PROP_IS_ROWS: g_value_set_boolean(value, r.rows); break;
    case PROP_OVERRIDDEN: g_value_set_boolean(value, r.overridden); break;
    default: G_OBJECT_WARN_INVALID_PROPERTY_ID(obj, id, spec);
    }
}

static void mc2vr_property_item_class_init(Mc2vrPropertyItemClass *klass)
{
    GObjectClass *oc = G_OBJECT_CLASS(klass);
    oc->dispose = mc2vr_property_item_dispose;
    oc->finalize = mc2vr_property_item_finalize;
    oc->get_property = mc2vr_property_item_get_property;
    auto ro = GParamFlags(G_PARAM_READABLE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);
    props[PROP_KEY] = g_param_spec_string("key", nullptr, "The dotted key path", nullptr, ro);
    props[PROP_NAME] = g_param_spec_string("name", nullptr, "The key as shown", nullptr, ro);
    props[PROP_VALUE] = g_param_spec_string("value", nullptr, "A leaf's value (inline TOML)", nullptr, ro);
    props[PROP_ORIGIN] = g_param_spec_int("origin", nullptr, "Where the value comes from (Origin)", 0, 3, 0, ro);
    props[PROP_SOURCE] = g_param_spec_string("source", nullptr, "The layer it comes from", nullptr, ro);
    props[PROP_EDITABLE] = g_param_spec_boolean("editable", nullptr, "Settable in the document's layer", FALSE, ro);
    props[PROP_IS_TABLE] = g_param_spec_boolean("is-table", nullptr, "A table (children)", FALSE, ro);
    props[PROP_IS_ROWS] = g_param_spec_boolean("is-rows", nullptr, "A row array", FALSE, ro);
    props[PROP_OVERRIDDEN] = g_param_spec_boolean("overridden", nullptr, "A table holding a key set above stock",
                                                  FALSE, ro);
    g_object_class_install_properties(oc, N_PROPS, props);
}

Mc2vrPropertyItem *mc2vr_property_item_new(const PropertyRow &row)
{
    auto *self = MC2VR_PROPERTY_ITEM(g_object_new(MC2VR_TYPE_PROPERTY_ITEM, nullptr));
    *self->row = row;
    *self->key = join_path(row.path);
    if (row.table)
        self->children = g_list_store_new(MC2VR_TYPE_PROPERTY_ITEM);
    return self;
}

void mc2vr_property_item_update(Mc2vrPropertyItem *self, const PropertyRow &row)
{
    PropertyRow &r = *self->row;
    g_return_if_fail(r.path == row.path && r.table == row.table);
    GObject *obj = G_OBJECT(self);
    g_object_freeze_notify(obj);
    auto set = [&](auto &field, const auto &v, int prop) {
        if (field != v) {
            field = v;
            g_object_notify_by_pspec(obj, props[prop]);
        }
    };
    set(r.name, row.name, PROP_NAME);
    set(r.value, row.value, PROP_VALUE);
    set(r.display, row.display, PROP_VALUE);
    set(r.link, row.link, PROP_VALUE);
    set(r.origin, row.origin, PROP_ORIGIN);
    set(r.source, row.source, PROP_SOURCE);
    set(r.editable, row.editable, PROP_EDITABLE);
    set(r.rows, row.rows, PROP_IS_ROWS);
    set(r.overridden, row.overridden, PROP_OVERRIDDEN);
    r.depth = row.depth;
    g_object_thaw_notify(obj);
}

const PropertyRow &mc2vr_property_item_get_row(Mc2vrPropertyItem *self)
{
    return *self->row;
}

const KeyPath &mc2vr_property_item_get_path(Mc2vrPropertyItem *self)
{
    return self->row->path;
}

GListStore *mc2vr_property_item_get_children(Mc2vrPropertyItem *self)
{
    return self->children;
}
