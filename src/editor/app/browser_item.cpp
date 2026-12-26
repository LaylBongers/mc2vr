#include "editor/app/browser_item.hpp"

#include <string>

using namespace mc2vr::editor;

struct _Mc2vrBrowserItem {
    GObject parent_instance;
    guint root;
    gboolean folder, read_only;
    std::string *path, *id, *name, *kind, *override_file;
};

G_DEFINE_FINAL_TYPE(Mc2vrBrowserItem, mc2vr_browser_item, G_TYPE_OBJECT)

namespace {

enum { PROP_0, PROP_ROOT, PROP_IS_FOLDER, PROP_PATH, PROP_ID, PROP_NAME, PROP_ASSET_KIND, PROP_READ_ONLY, PROP_OVERRIDE_FILE, PROP_ICON_NAME, N_PROPS };
GParamSpec *props[N_PROPS];

const char *icon_for(const std::string &kind, bool folder)
{
    if (folder)
        return "folder-symbolic";
    if (kind == "model" || kind == "rigid_model")
        return "x-office-drawing-symbolic";
    if (kind == "model_fragment" || kind == "template_fragment")
        return "insert-object-symbolic";
    if (kind == "template")
        return "x-office-document-symbolic";
    return "text-x-generic-symbolic";
}

}  // namespace

static void mc2vr_browser_item_init(Mc2vrBrowserItem *self)
{
    self->path = new std::string;
    self->id = new std::string;
    self->name = new std::string;
    self->kind = new std::string;
    self->override_file = new std::string;
}

static void mc2vr_browser_item_finalize(GObject *obj)
{
    auto *self = MC2VR_BROWSER_ITEM(obj);
    delete self->path;
    delete self->id;
    delete self->name;
    delete self->kind;
    delete self->override_file;
    G_OBJECT_CLASS(mc2vr_browser_item_parent_class)->finalize(obj);
}

static void mc2vr_browser_item_get_property(GObject *obj, guint id, GValue *value, GParamSpec *spec)
{
    auto *self = MC2VR_BROWSER_ITEM(obj);
    switch (id) {
    case PROP_ROOT: g_value_set_uint(value, self->root); break;
    case PROP_IS_FOLDER: g_value_set_boolean(value, self->folder); break;
    case PROP_PATH: g_value_set_string(value, self->path->c_str()); break;
    case PROP_ID: g_value_set_string(value, self->id->c_str()); break;
    case PROP_NAME: g_value_set_string(value, self->name->c_str()); break;
    case PROP_ASSET_KIND: g_value_set_string(value, self->kind->c_str()); break;
    case PROP_READ_ONLY: g_value_set_boolean(value, self->read_only); break;
    case PROP_OVERRIDE_FILE: g_value_set_string(value, self->override_file->c_str()); break;
    case PROP_ICON_NAME: g_value_set_string(value, mc2vr_browser_item_get_icon_name(self)); break;
    default: G_OBJECT_WARN_INVALID_PROPERTY_ID(obj, id, spec);
    }
}

static void mc2vr_browser_item_class_init(Mc2vrBrowserItemClass *klass)
{
    GObjectClass *oc = G_OBJECT_CLASS(klass);
    oc->finalize = mc2vr_browser_item_finalize;
    oc->get_property = mc2vr_browser_item_get_property;
    auto ro = GParamFlags(G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);
    props[PROP_ROOT] = g_param_spec_uint("root", nullptr, "The root (Browser index)", 0, G_MAXUINT, 0, ro);
    props[PROP_IS_FOLDER] = g_param_spec_boolean("is-folder", nullptr, "A folder (else an asset)", FALSE, ro);
    props[PROP_PATH] = g_param_spec_string("path", nullptr, "The folder's path; an asset's folder", "", ro);
    props[PROP_ID] = g_param_spec_string("id", nullptr, "What opens the asset (\"\" for a folder)", "", ro);
    props[PROP_NAME] = g_param_spec_string("name", nullptr, "The shown name", "", ro);
    props[PROP_ASSET_KIND] = g_param_spec_string("asset-kind", nullptr, "The asset kind (\"\" for a folder)", "", ro);
    props[PROP_READ_ONLY] = g_param_spec_boolean("read-only", nullptr, "From a read-only root", FALSE, ro);
    props[PROP_OVERRIDE_FILE] = g_param_spec_string("override-file", nullptr, "A stock asset's override (\"\" = none)", "", ro);
    props[PROP_ICON_NAME] = g_param_spec_string("icon-name", nullptr, "A symbolic icon for the row", nullptr, ro);
    g_object_class_install_properties(oc, N_PROPS, props);
}

Mc2vrBrowserItem *mc2vr_browser_item_new_folder(guint root, const FolderNode &node, gboolean read_only)
{
    auto *self = MC2VR_BROWSER_ITEM(g_object_new(MC2VR_TYPE_BROWSER_ITEM, nullptr));
    self->root = root;
    self->folder = TRUE;
    self->read_only = read_only;
    *self->path = node.path;
    *self->name = node.name;
    return self;
}

Mc2vrBrowserItem *mc2vr_browser_item_new_asset(guint root, const BrowserEntry &entry, gboolean read_only)
{
    auto *self = MC2VR_BROWSER_ITEM(g_object_new(MC2VR_TYPE_BROWSER_ITEM, nullptr));
    self->root = root;
    self->folder = FALSE;
    self->read_only = read_only;
    *self->path = entry.folder;
    *self->id = entry.id;
    *self->name = entry.name;
    *self->kind = entry.kind;
    *self->override_file = entry.override_file;
    return self;
}

guint mc2vr_browser_item_get_root(Mc2vrBrowserItem *self)
{
    return self->root;
}

gboolean mc2vr_browser_item_is_folder(Mc2vrBrowserItem *self)
{
    return self->folder;
}

const char *mc2vr_browser_item_get_path(Mc2vrBrowserItem *self)
{
    return self->path->c_str();
}

const char *mc2vr_browser_item_get_id(Mc2vrBrowserItem *self)
{
    return self->id->c_str();
}

const char *mc2vr_browser_item_get_name(Mc2vrBrowserItem *self)
{
    return self->name->c_str();
}

const char *mc2vr_browser_item_get_asset_kind(Mc2vrBrowserItem *self)
{
    return self->kind->c_str();
}

gboolean mc2vr_browser_item_get_read_only(Mc2vrBrowserItem *self)
{
    return self->read_only;
}

const char *mc2vr_browser_item_get_icon_name(Mc2vrBrowserItem *self)
{
    return icon_for(*self->kind, self->folder);
}

const char *mc2vr_browser_item_get_override_file(Mc2vrBrowserItem *self)
{
    return self->override_file->c_str();
}
