// The editor's app model (docs/editor.md): everything the GTK front end shows and does, without
// GTK: the GTK code stays thin. A Project is the asset directory (+ the game data for stock parents)
// and the set of open documents (one per tab). A Document edits one layer (asset file); it shows
// the resolved asset as domain views (a model's nodes and materials, a template's components) and
// raw properties, each value with its provenance, and its view is the model the packager would
// build from the current (unsaved) layers. A stock asset (a StockRef) opens as a read-only
// Document. Layer changes are announced to observers with
// the open documents whose resolved view they change (cross-tab refresh).
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#include "assets/assets.hpp"
#include "assets/inherit.hpp"
#include "assets/layer.hpp"
#include "assets/names.hpp"
#include "assets/preview.hpp"

namespace mc2vr::assets {
class Animation;
struct AnimationTable;
class ModelSchema;
class TemplateSchema;
class WadReader;
class World;
struct Texture;
}  // namespace mc2vr::assets

namespace mc2vr::editor {

namespace fs = std::filesystem;
using assets::KeyPath;
using assets::Value;

struct ProjectPaths {
    fs::path assets;                     // the repo's assets/
    std::optional<fs::path> game_data;   // <GAME_DIR>/data: stock models, the template database
    std::optional<fs::path> glb_dir;     // exported .glb sources of rigid models (build/assets)
    std::vector<fs::path> name_tables;   // the repo's recovered names (docs/reverse_engineering/data)
};

// Where a resolved key comes from, relative to the document's layer.
enum class Origin { Stock, Parent, Fragment, ThisLayer };
const char *origin_name(Origin o);

// What a value is, from the schema (docs/editor.md "Field types"): the widget that edits it.
enum class ValueType {
    Text,     // no known type: inline TOML text (the fallback)
    Int,      // a bounded integer (min..max): TDB ints, bitfields, unmapped enum fields
    Float,
    Bool,     // a 1-bit bitfield, a BoolEnum field (written true / false)
    String,   // plain text (written quoted)
    Reference,   // a reference (FieldType::ref): an asset, a node of a model, a parent's component
    References,  // a list of references (include, remove)
    Name,        // a name hash that refers to nothing the editor knows (a shader, a sound, ...)
    Choice,   // one of `options` (strings: a wad)
    Enum,     // a TDB enum field: one of `choices` (written as the value)
    Flags,    // a material's flag list (MATERIAL_FLAGS)
    Vector,   // a fixed number of numbers (vec3, pose, colours, ...)
    List,     // a list of strings (names, paths), edited comma-separated
};

struct FieldType {
    ValueType type = ValueType::Text;
    double min = 0, max = 0;            // Int, an integer Vector: the range
    double step = 0;                    // a float spin button's step (0 = 0.01)
    bool integer = false;               // Vector: integer components
    std::vector<std::string> labels;    // Vector: one per component ("X", "Y", "Z")
    int columns = 0;                    // Vector: components per line (0 = all on one line)
    std::vector<std::string> rows;      // Vector: a label per line ("diffuse", ...), optional
    std::string enum_name;              // Enum: the TDB enum type
    std::vector<std::pair<std::string, std::int64_t>> choices;   // Enum: value name, value
    std::vector<std::string> options;   // Choice: the strings
    bool clearable = false;             // Reference, Name: may be None (0 / empty)
    bool ordered = false;               // References: the order means something (include)
    // Reference / References: what is referenced and how it is written (docs/editor.md "References").
    enum class Target { Asset, Node, Component } ref = Target::Asset;
    enum class Storage { Hash, TemplateId, AssetName, FragmentPath, ComponentName } storage = Storage::Hash;
    std::vector<std::string> kinds;     // Asset: the asset kinds offered ("model", "rigid_model")
    std::string category;               // Asset: the template category offered (template_category; "" = any)
    std::string model;                  // Node: the model whose nodes ("" = a host to choose)
    enum class Nodes { All, Bones, Hardpoints } nodes = Nodes::All;   // Node: which the picker shows
    // Node: whose nodes: the model edited; else a model to choose (Document::node_hosts): the
    // template's own model first, or ours first (a node on the wearer).
    enum class Hosts { Edited, Own, Wearer } hosts = Hosts::Own;
    bool names = false;                 // List: the items are names / hashes (shown resolved)
};
const char *value_type_name(ValueType t);

// One row of the Raw view: the resolved tree flattened depth-first (and a domain view's Field).
struct PropertyRow {
    int depth = 0;
    std::string name;        // the key as shown ("[0]" for a row)
    KeyPath path;            // as written in a file (rows: "0", "1", ...)
    bool table = false;      // a table / row array (no value)
    bool rows = false;       // a row array
    std::string value;       // leaf: inline TOML
    std::string display;     // leaf: the value as shown, hashes named ("sportbike (CAC9D01F)"); "" = value
    std::string link;        // leaf: the asset the value references, a document id to open (our override's
                             // file, else the stock id); "" = none (docs/editor.md "References")
    Origin origin = Origin::Stock;
    std::string source;      // the layer label ("stock vz.wad:pmc_hum_jen", "rigs/player_gear.toml")
    bool editable = false;   // can be set in the document's layer
    bool overridden = false; // a table: holds a key set above stock (shown expanded)
    // Domain view fields only (docs/editor.md "Field types"):
    Value data;              // leaf: the resolved value
    FieldType type;          // what it is (Text: unknown)
    std::string locked;      // not editable: why, and where to edit it instead ("" = editable)
};

// ---- Typed field values (docs/editor.md "Field types"): a Field's value read as its type, and a
// new value of it (Document::set_value).
// An Int / Enum / Bool field's value: a number, a bool or 8 hex digits (a TDB u32 field as written).
std::int64_t field_int(const PropertyRow &f);
// A Vector field's component k (0 if absent).
double field_number(const PropertyRow &f, std::size_t k);
// A Vector field's value with the given components replaced (the others as they are).
Value vector_value(const PropertyRow &f, const std::vector<std::pair<std::size_t, double>> &set);
// "a, b, c" as a list of strings (empty items dropped; "name (HASH)" as the name).
Value list_value(const std::string &comma_separated);
// The items of a List field as edited ("a, b, c").
std::string list_edit_text(const PropertyRow &f);
// A Flags field: whether a named flag is set; the list with it set (others of its field cleared) or
// cleared, as `materials` prints it (unnamed bits kept).
bool flag_set(const PropertyRow &f, const std::string &flag);
Value flags_value(const PropertyRow &f, const std::string &flag, bool on);
// A Reference / Name field's value (or a References item) as shown: the resolved name ("" =
// unknown), the 8 hex digits (hash / id storage), and whether it is None (0 / empty, unbound).
struct NameParts {
    std::string name, hash;
    bool none = false;
};
NameParts name_parts(const PropertyRow &f);
NameParts item_parts(const PropertyRow &f, const Value &item);
// A References field's items as strings.
std::vector<std::string> list_items(const PropertyRow &f);
// A list of strings as a value.
Value strings_value(const std::vector<std::string> &items);
// A Reference / Name field cleared to None (Clear): 0 for hash / id storage and names, else the
// empty string.
Value clear_value(const PropertyRow &f);

// The rows shown for a filter (case-insensitive substring of the dotted key path or the value):
// the matching rows and their ancestors, in order; all rows for an empty filter.
std::vector<PropertyRow> filter_properties(const std::vector<PropertyRow> &rows, const std::string &filter);
// "nodes.HP_VR_BeltSecondary.offset"
std::string join_path(const KeyPath &path);
// An asset file's top-level keys that aren't content: kind, inherits, id, include, remove, wad.
const std::vector<std::string> &meta_keys();

// ---- Domain views (docs/editor.md "Domain views") ------------------------------------------------
// What the per-kind editors show, built on the resolver: the engine's structure (a model's node
// hierarchy and materials, a template's components and rows), each value with its provenance.

// A view as built and why it is empty ("" = it resolved; else the resolver's error).
template <class T>
struct Resolved {
    T value;
    std::string error;
};

// One resolved value of a domain view: a leaf row (name, key path as written, value, display,
// link, origin, source, editable, data, type, locked; depth / table / rows unused).
using Field = PropertyRow;
// Why a stock document's fields are locked.
inline const char *const STOCK_LOCKED = "Create an override to edit";

// A HIER node's kind: flag 1 = a skeleton bone, flag 0 = a hardpoint (PgHardpoints: not in the
// skeleton, posed as parent x local; docs/reverse_engineering/hardpoints.md).
enum class NodeKind { Bone, Hardpoint };
const char *node_kind_name(NodeKind k);

struct ModelNode {
    std::string name;            // the key as written: our hardpoint's name, a stock node's name, else 8 hex digits
    std::string label;           // "Bone_Hips (24C5009C)"; a name that is a hash: just it
    std::uint32_t hash = 0;
    NodeKind kind = NodeKind::Bone;
    int parent = -1;             // index in ModelNodes::nodes, -1 = a root
    std::vector<int> children;   // indices, in order
    Origin origin = Origin::Stock;   // who created the node
    std::string source;
    bool editable = false;       // a hardpoint of the document's layer (set_hardpoint)
    std::array<double, 3> offset{0, 0, 0};     // a hardpoint's authored values; a stock node's offset
    std::array<double, 3> rotation{0, 0, 0};   // from its parent's rest origin (no rotation)
    std::vector<Field> fields;   // as resolved: parent, offset, rotation, ...
};

struct ModelNodes {
    std::vector<ModelNode> nodes;   // the stock HIER order, then the layers' hardpoints
    std::vector<int> roots;
    // The node of a name (by name hash: a name or 8 hex digits), -1 if none.
    int find(const std::string &name) const;
};

struct ModelMaterial {
    std::string name;    // the key as written (a name, else 8 hex digits)
    std::string label;   // "DefaultLib.hair (1234ABCD)"
    Origin origin = Origin::Stock;
    std::string source;
    std::vector<Field> fields;   // shader, surface, flags, textures, colours, ...
};

// A template component: single-row (fields) or multi-row (rows, each with its fields; rows are
// set whole in a file: a row field's edit restates every row into the layer, Document::set_rows).
struct TemplateRow {
    std::string name;   // "[0]"
    KeyPath path;       // {component, "<index>"}
    std::size_t index = 0;
    Origin origin = Origin::Stock;
    std::string source;
    std::vector<Field> fields;
};
struct TemplateComponent {
    std::string name;
    KeyPath path;
    Origin origin = Origin::Stock;
    std::string source;
    bool overridden = false;   // holds a value set above stock
    bool multi_row = false;
    bool editable = false;     // settable in the layer (its rows added, removed, reordered)
    std::vector<Field> fields;
    std::vector<TemplateRow> rows;
};

// A hardpoint (new HIER node) of the document's layer, as authored.
struct Hardpoint {
    std::string name;
    std::string parent;
    std::array<double, 3> offset{0, 0, 0};
    std::array<double, 3> rotation{0, 0, 0};
};

// What the game would attach to a model's hardpoints (docs/editor.md "Attachments"): a template
// row of the resolved world (stock + our templates, as the packager builds it) whose hardpoint
// field names a node of the host model: an `EquipmentDock` RemoteHardpoint (a holster: on any
// model with that node), a `PhysicalLink` Hardpoint or an `EquipmentLink` DockHardpoint (on the
// templates whose ModelName is the host). Placed as the engine places it: the item's `local`
// hardpoint on the host's (host hardpoint x inverse(item local hardpoint)).
struct Attachment {
    std::string key;              // stable: "<component>:<row owner id>:<row group index>"
    std::string component;        // "EquipmentDock", "PhysicalLink", "EquipmentLink"
    std::uint32_t owner = 0;      // the template holding the row (EquipmentDock: the item itself)
    std::uint32_t item = 0;       // the template attached
    std::string item_name;        // its Name ("" = unknown)
    std::uint32_t model = 0;      // the item's ModelName.Model (0 = none: nothing to draw)
    std::uint32_t hardpoint = 0;  // the host's node
    std::uint32_t local = 0;      // the item model's node put on it (0 = the item's origin)
    // A seated rider (component "SeatLink": a vehicle seat's rider on the seat's hips hardpoint
    // HP_VR_SeatHips_<seat hardpoint>; item = the seat template, model = the player skeleton): the
    // model posed with the seat's clip (assets::seat_fit::seated_clip), its seated pelvis on the
    // hardpoint, so an edit of the hips shows where the rider would sit. 0 = an ordinary attachment.
    std::uint32_t clip = 0;
    bool mid = false;
};

// A shown attachment as drawn: its mesh placed at `local` x the host node's rest (row vectors).
struct ViewAttachment {
    std::string key;                               // Attachment::key
    std::string hardpoint;                         // the host node's name (node_names)
    int node = -1;                                 // the host node it follows (a preview moves it); -1:
                                                   // none, placed by `local` alone (the seat preview's vehicle)
    std::array<double, 16> local{};                // inverse of the item's local hardpoint rest
    std::shared_ptr<const assets::Preview> mesh;   // the item's model (never null)
};

// What a viewport draws. Immutable once published (shared with the viewports); a transform
// preview publishes a new View sharing the mesh. The selection isn't part of it (the viewport
// draws the document's selected node: View::node_of).
struct View {
    std::string label;                    // "pmc_hum_chris (preview of rigs/player_gear.toml)"
    std::string error;                    // why there is nothing to draw (no game data, a build error)
    std::shared_ptr<const assets::Preview> mesh;   // the built model (never null; empty on error)
    std::vector<assets::PreviewNode> nodes;        // the skeleton drawn: the built rest, or a preview's / a pose's
    // `nodes` are a pose (an animation's): the mesh is skinned by them (its binds: Preview::binds),
    // else drawn as built
    bool posed = false;
    std::vector<std::string> node_names;  // per node: its name, else 8 hex digits
    std::vector<int> hardpoints;             // node indices of the layer's hardpoints
    std::vector<std::string> hardpoint_names;   // their names (parallel to hardpoints)
    std::vector<ViewAttachment> attachments;    // the shown attachments (Document::show_attachment)
    // The textures the meshes' materials name (the mesh's and the attachments'), by name hash;
    // one that doesn't resolve is absent (drawn grey).
    std::map<std::uint32_t, std::shared_ptr<const assets::Texture>> textures;
    int node_of(const std::string &hardpoint) const;   // the hardpoint's node index, -1 if not drawn
    // The node a selection names: a hardpoint's, else the last node of that name (node_names); -1.
    int node_named(const std::string &name) const;
};

// A stock asset of the game data, shown read-only: a Model or an Animation of vz.wad (by name, or 8
// hex digits where the name is unknown) or a template of the `world` database (by its Name). Its
// document id is "stock:<kind>/<name>".
struct StockRef {
    std::string kind;   // "model" / "template" / "animation"
    std::string name;
    std::string id() const { return "stock:" + kind + "/" + name; }
    // A kind we override (model, template; not an animation).
    bool overridable() const { return kind == "model" || kind == "template"; }
    // The ref of a stock document id; nullopt for anything else (an asset file).
    static std::optional<StockRef> parse(const std::string &id);
};

// A vehicle seat an animation is previewed in (Document::set_seat; docs/editor.md "Animation
// editor"): the vehicle template's Name and the seat's SeatLink row.
struct SeatRef {
    std::string vehicle;
    std::size_t seat = 0;
    bool operator==(const SeatRef &) const = default;
};

// A seat of a vehicle template as the seat preview reads it (Project::vehicle_seats): its SeatLink
// row, the clips its rider plays (the AnimationTables' best match), the vehicle's model.
struct VehicleSeat {
    std::string name;                 // SeatLink.NAME ("seat_driver"), else 8 hex digits
    std::uint32_t name_hash = 0;
    std::uint32_t hardpoint = 0;      // SeatLink.Hardpoint: the vehicle model's node the rider sits on
    std::uint32_t model = 0;          // the vehicle's ModelName.Model
    std::uint32_t vehicle_class = 0, vehicle_name = 0;   // the vehicle's VehicleAnimationSet
    // The rider's clips: idle and the car steer actions (steer L2, L1, R1, R2), the analog steer (a
    // bike's scrubbed clip); {label, clip hash}; a clip the tables don't resolve is left out.
    std::vector<std::pair<std::string, std::uint32_t>> clips;
};

class Project;
struct BrowserEntry;

// One open asset file (a tab): its layer, the fragment's preview host, the selected node, the
// cached view. Unsaved edits live in the layer (in memory, part of what resolves for every
// document) until saved or reverted. A stock document has no layer: not editable (every edit,
// save, revert, undo throws AssetError), its properties all stock, its view the stock model.
class Document {
public:
    Document(Project &project, assets::Layer &layer);
    Document(Project &project, StockRef stock);

    // The asset file; a stock document's id (StockRef::id).
    const std::string &file() const;
    bool editable() const { return layer_ != nullptr; }
    // What a tab calls it: the name with its engine identity, a template's id or else the name
    // hash ("pmc_hum_jen (0BBA3066)", "Assault Rifle (8000436F)"; a name that is a hash: just
    // it); a fragment (no engine identity) just its name.
    std::string title() const;
    const std::optional<StockRef> &stock() const { return stock_; }
    std::string kind() const;
    bool fragment() const;                // a model_fragment / template_fragment
    bool dirty() const;

    // A fragment is shown on one of the assets including it (default: the first).
    std::vector<std::string> included_by() const;
    const std::string &preview_host() const { return host_; }
    void set_preview_host(const std::string &file);

    // The resolved asset (a fragment: its host's) with provenance; empty with the error if it
    // doesn't resolve. Rows of kinds that don't inherit (rigid_model, script) are the file's keys.
    Resolved<std::vector<PropertyRow>> properties() const;

    // The domain views (docs/editor.md "Domain views"); empty with the error if the asset doesn't
    // resolve. Memoized with the resolved asset they share until a change the document depends on
    // (invalidate): the outline, the inspectors and the Raw view of one refresh resolve once.
    // A model's node hierarchy (model, model_fragment: the host's; a stock model).
    const Resolved<ModelNodes> &model_nodes() const;
    // A model's materials (a rigid_model: its file's `materials`).
    const Resolved<std::vector<ModelMaterial>> &model_materials() const;
    // A template's components (template, template_fragment: the host's; a stock template).
    const Resolved<std::vector<TemplateComponent>> &template_components() const;

    // Sets a leaf of the layer. The edit is checked by resolving (and building the view of a
    // model); if that fails the layer is left unchanged and the error thrown. A row field
    // ({component, index, field} of a multi-row component) restates the rows (set_rows).
    void set_value(const KeyPath &path, const Value &value);

    // Structure edits: each one layer edit (one undo step), checked as set_value.
    // A new hardpoint `[nodes.<name>]` under the node `parent`, at zero offset / rotation; selected.
    // Refused for a name the model already has.
    void add_hardpoint(const std::string &name, const std::string &parent);
    // Deletes one of the layer's hardpoints (refused while a hardpoint below names it as parent).
    void remove_hardpoint(const std::string &name);
    // A multi-row component's resolved rows as row tables (field name -> value), the inherited
    // ones restated: what the layer must hold to change any of them (rows are set whole).
    std::vector<Value> rows(const std::string &component) const;
    // Sets a multi-row component's whole row list in the layer.
    void set_rows(const std::string &component, std::vector<Value> rows);
    // A new row of a multi-row component: every field at zero (a pose at identity).
    Value new_row(const std::string &component) const;
    // Row edits on set_rows: a new row appended, one removed, one moved to `to` (order is data).
    void add_row(const std::string &component);
    void remove_row(const std::string &component, std::size_t index);
    void move_row(const std::string &component, std::size_t index, std::size_t to);
    // The components a template doesn't have yet (the world's, and its fieldless types), and one
    // added: a multi-row one with one new row, a single-row one as an empty table (the reader's
    // defaults).
    std::vector<std::string> addable_components() const;
    void add_component(const std::string &component);
    // Whether `component` is a multi-row one (rows) of the template database.
    bool multi_row(const std::string &component) const;
    // set_value from inline TOML text (`[0.1, 0, 0]`, `"Bone_Hips"`, `1.5`): the Raw view's edits.
    void set_property(const KeyPath &path, const std::string &toml_text);
    // Removes the layer's key (falls back to what the layers below give). A row field
    // ({component, index, field}): the field left out of the restated row (its zero).
    void reset_property(const KeyPath &path);
    // A Name field's new value from typed text: a name (hashed by the build) or 8 hex digits;
    // throws if empty.
    Value name_value(const std::string &typed) const;
    // A Reference's value (raw, its storage form) for a picked asset: a model by its name, a
    // template by its id, an inherited asset by its name, a fragment by its path; throws if it
    // has none.
    std::string reference_value(const Field &f, const BrowserEntry &picked) const;
    // A Node reference: the models whose nodes may be meant (the field's model, else the
    // template's own model then our models; the first is the default).
    std::vector<std::string> node_hosts(const Field &f) const;
    // A model's nodes (our asset of that name, resolved with its unsaved layers; else stock).
    Resolved<ModelNodes> nodes_of(const std::string &model) const;
    // A Component reference: the components the parent gives (what `remove` can name).
    std::vector<std::string> parent_components() const;
    // Where Open goes for a Reference value / References item: a document id ("" = nowhere).
    std::string link_of(const Field &f, const Value &v) const;
    // Open for a Node reference: selects the node in the open document of its model, if any.
    void show_node(const Field &f, const std::string &node) const;
    // The file's own meta keys (kind, inherits, id, include, remove, wad) as fields; include and
    // remove (inheriting kinds) also where the file doesn't write them yet (empty lists). Memoized.
    const std::vector<Field> &file_fields() const;
    const Project &project() const { return *project_; }

    // The hardpoints (`[nodes.<name>]`) the layer defines, by name (memoized: a gizmo drag asks on
    // every pointer motion).
    const std::vector<Hardpoint> &hardpoints() const;
    std::optional<Hardpoint> hardpoint(const std::string &name) const;
    // Model units per unit of a hardpoint's authored offset: a rigid_model's `scale` (its built
    // model scales the offsets with the mesh), else 1.
    double hardpoint_scale() const;
    // Writes a hardpoint's offset / rotation into the layer: only the components that changed (an
    // unchanged component keeps its authored value and type).
    void set_hardpoint(const std::string &name, const std::array<double, 3> &offset, const std::array<double, 3> &rotation);
    // The selected node ("" = none): one of the layer's hardpoints (editable), or any node by name
    // (picked in the viewport or the node tree to inspect it: read-only). Announced as a Selection
    // change (no rebuild). A selected hardpoint that an edit removes falls back to the first
    // hardpoint; another selected node stays selected.
    void select_node(const std::string &name);
    const std::string &selected_node() const { return selected_; }

    // The cheap path of a transform drag (a gizmo; `offset` as authored): moves the hardpoint's node, and the hardpoints
    // parented below it, in the cached view only: no layer change, no rebuild, announced as a
    // Preview change of this document. The drag's end commits with set_hardpoint (a full rebuild).
    // False (nothing moved) if no built view draws the hardpoint.
    bool preview_hardpoint(const std::string &name, const std::array<double, 3> &offset, const std::array<double, 3> &rotation);
    // The values of the last preview_hardpoint the view shows (nullopt once the view is rebuilt).
    const std::optional<Hardpoint> &previewed() const { return previewed_; }

    // The model to draw, rebuilt (lazily) after a change of any layer it resolves from.
    std::shared_ptr<const View> view();

    // What the game would attach to the model's hardpoints (model, model_fragment on its host,
    // stock models; empty for other kinds), in hardpoint order (the host's node order), then the
    // world's row order. Memoized until a change the document depends on or a template change.
    const Resolved<std::vector<Attachment>> &attachments() const;
    // Shown attachments are drawn in the view (a new View sharing the mesh, announced as a View
    // change); by default the first of each hardpoint our layers add (the engine docks one item
    // on a hardpoint at a time).
    bool attachment_shown(const std::string &key) const;
    void show_attachment(const std::string &key, bool shown);

    // The asset files this document resolves from: its own, the host's (a fragment), the
    // includes and our parents. An edit of one of them changes what it shows.
    std::set<std::string> depends_on() const;

    void save();
    // Back to the file on disk: an undo step like an edit.
    void revert();
    // The layer's edit history (Project::undo / redo for this file).
    bool can_undo() const;
    bool can_redo() const;
    void undo();
    void redo();

    // A stock document: our override of it ("" = none: Project::override_of), and that override
    // created if there is none (Project::create_override); its file.
    std::string override_file() const;
    std::string create_override();
    // A stock document of a kind we override (StockRef::overridable).
    bool overridable() const { return stock_ && stock_->overridable(); }

    // ---- An animation document (a stock clip; model/animation.cpp, docs/editor.md "Animation
    // editor"): its view is a model posed by the clip at the document's time.
    // The clip (Project::animation); AssetError if it doesn't decode.
    std::shared_ptr<const assets::Animation> animation() const;
    // The model the clip is shown on, by name (default pmc_hum_mattias): ours as built from the
    // current layers, else the stock one. Announced as a View change (rebuilt).
    const std::string &skeleton() const { return skeleton_; }
    void set_skeleton(const std::string &model);
    // The time shown (s, clamped to the clip). Poses the view without a rebuild (a new View sharing
    // the mesh), announced as a Preview change.
    double time() const { return time_; }
    void set_time(double t);
    // Whether the root-motion track (Animation::root_track) moves the model; off (the default): in
    // place, the track's translation held at frame 0 (the engine moves the object by it instead).
    // Re-poses as set_time.
    bool root_motion() const { return root_motion_; }
    void set_root_motion(bool on);
    // The seat preview: the rider sits on the seat's hardpoint (rider space = the hardpoint's rest,
    // the clip moving the body through Bone_Root), the vehicle model shown around it; nullopt =
    // none (the model alone). Announced as a View change; the Project keeps it as the seat new
    // animation documents start with.
    const std::optional<SeatRef> &seat() const { return seat_; }
    void set_seat(const std::optional<SeatRef> &seat);

private:
    friend class Project;
    const assets::Asset &asset() const;   // the layer's asset; a stock document's stand-in
    // "pmc_hum_chris (preview of rigs/player_gear.toml)", "pmc_hum_jen (stock)"
    std::string view_label(const assets::Asset &target) const;
    void require_editable() const;
    // Replaces the layer's data as one edit: checked (resolving, building a model), rolled back
    // with the error if that fails, else announced (one undo step).
    void apply(Value next);
    // A leaf row's display (hashes named) and link (the asset its value references).
    void annotate(PropertyRow &r, const Value &v) const;
    // A domain field's type from the schema of its asset kind (docs/editor.md "Field types").
    void type_field(Field &f) const;
    // Where a resolved key comes from, relative to this layer.
    Origin origin_of(const assets::SourceRef &s) const;
    // A resolved leaf as a field (annotated; `editable`: settable in this layer).
    Field field_of(const assets::Entry &e, const KeyPath &path, bool editable) const;
    // A resolved table's leaves as fields (sub-tables flattened: "a.b").
    void fields_of(const assets::Table &t, const KeyPath &path, bool editable, std::vector<Field> &out,
                   const std::string &prefix = {}) const;
    // The stock model's node kinds (by hash: bone or not), read once per stock model.
    const std::map<std::uint32_t, bool> &stock_bones(const assets::Asset &target) const;
    const assets::Asset *target() const;   // the asset that resolves: the document's own or the host
    // The target resolved (memoized; its error rethrown as AssetError).
    const assets::Table &resolve_target() const;
    // The domain views as built.
    Resolved<ModelNodes> make_model_nodes() const;
    Resolved<std::vector<ModelMaterial>> make_model_materials() const;
    Resolved<std::vector<TemplateComponent>> make_template_components() const;
    std::vector<Field> make_file_fields() const;
    std::vector<Hardpoint> make_hardpoints() const;
    // Drops the memoized resolution and views (what the layers resolve to changed).
    void forget() const;
    std::shared_ptr<View> build_view() const;
    // The view of a built model (the node names, the hardpoints found).
    std::shared_ptr<View> view_of(const assets::Model &model, const std::vector<assets::Model> &split = {}) const;
    // A model file with its split files ([q]: the GEOM-only Q<q> file: ModelOverride::split).
    std::shared_ptr<View> view_of(const assets::Bytes &data, const std::array<std::optional<assets::Bytes>, 3> &split) const;
    void invalidate();
    // The shown attachments placed into `v` (its nodes), with every texture `v` draws.
    void attach(View &v) const;
    // Whether a change of `file` changes the attachments: a template, or a shown item's model.
    bool attachments_use(const std::string &file) const;
    const std::set<std::string> &shown_attachments() const;

    Project *project_;
    assets::Layer *layer_ = nullptr;
    std::optional<StockRef> stock_;
    assets::Asset stock_asset_;            // a stock document's {name, file = its id, kind}
    std::string host_;
    std::vector<std::string> hosts_;       // included_by() when last checked
    std::string selected_;
    bool selected_foreign_ = false;           // the selection is a node, not one of the layer's hardpoints
    std::optional<Hardpoint> previewed_;
    // Memoized (forget)
    mutable std::optional<assets::Table> resolved_;
    mutable std::string resolve_error_;
    mutable std::optional<Resolved<ModelNodes>> nodes_;
    mutable std::optional<Resolved<std::vector<ModelMaterial>>> materials_;
    mutable std::optional<Resolved<std::vector<TemplateComponent>>> components_;
    mutable std::optional<std::vector<Field>> file_fields_;
    mutable std::optional<std::vector<Hardpoint>> hardpoints_;
    mutable std::string bones_of_;                  // the stock model stock_bones_ holds
    mutable std::map<std::uint32_t, bool> stock_bones_;
    mutable std::optional<Resolved<std::vector<Attachment>>> attachments_;
    mutable std::optional<std::set<std::string>> shown_;   // unset: the default (attachment_shown)
    std::shared_ptr<const View> view_;
    // an animation document
    std::string skeleton_ = "pmc_hum_mattias";
    double time_ = 0;
    bool root_motion_ = false;
    std::optional<SeatRef> seat_;
    mutable std::optional<std::array<double, 16>> seat_rest_;   // the seat hardpoint's rest (the built view's)
    std::shared_ptr<View> build_animation_view() const;
    // `v`'s nodes posed at time_ (its mesh's rest nodes, the clip, the seat placement).
    void pose(View &v) const;
};

// A change announced to the observers.
struct Change {
    enum class Type {
        Edited,     // a layer's data changed (set, reset, hardpoint move, undo / redo)
        Saved,      // a layer written (its data unchanged)
        Reverted,   // a layer back to the file on disk
        Created,    // a new asset file (Project::create): the asset set changed
        Removed,    // a new file dropped unsaved (Project::close discarding it): the asset set changed
        View,       // one document's own view state changed (its preview host): rebuilt
        Selection,  // one document's selected node (no rebuild)
        Preview,    // one document's view moved by preview_hardpoint (no rebuild, the layer unchanged)
    };
    Type type;
    std::string file;                   // the layer / document concerned
    std::vector<std::string> affected;  // open documents whose resolved view or state changed
};
using Observer = std::function<void(const Change &)>;

// A new asset file: `<category>/<name>.toml` (the name encoded as a file stem) holding `kind` (and `inherits` if set).
struct NewAsset {
    std::string category;   // a category directory: models, rigs, templates, scripts
    std::string kind;       // one the category holds (assets::category_kinds)
    std::string name;       // the engine name, the file's stem encoded (assets::file_stem_of; a fragment: any name)
    std::string inherits;   // the parent's engine name (model / template), "" = none
    std::string file() const { return category + "/" + assets::file_stem_of(name) + ".toml"; }
};

class Project {
public:
    explicit Project(ProjectPaths paths);
    ~Project();

    const ProjectPaths &paths() const { return paths_; }
    const assets::Assets &assets() const { return *assets_; }
    // Engine names by hash: the name tables, the stock models', our assets' and the exe's strings
    // (docs/editor.md "Names").
    const assets::NameTable &names() const { return names_; }
    // The stock template's Name of a template id ("" if none; needs game data).
    std::string template_name(std::uint32_t id) const;
    // Our template's category (template_category of the stock template it overrides or derives
    // from; "" for none, another kind or without game data).
    std::string template_category_of(const assets::Asset &a) const;
    // vz.wad's Models by hash (with game data).
    const std::set<std::uint32_t> &stock_models() const { return stock_models_; }
    // vz.wad's Animations (ASET class 16, skeletal and material) by hash: the block holding each
    // (the stock root's folder).
    const std::map<std::uint32_t, std::string> &stock_animations() const { return stock_animations_; }
    // A stock clip by name hash, decoded once and shared; AssetError if vz.wad has none or it isn't
    // a skeletal clip.
    std::shared_ptr<const assets::Animation> animation(std::uint32_t hash) const;
    // A vehicle template's seats (its SeatLink rows) with their rider clips, from the stock world
    // and vz.wad's AnimationTables (the action table and the vehicle animation table); empty for a
    // template without seats. AssetError without game data or for a Name no stock template has.
    std::vector<VehicleSeat> vehicle_seats(const std::string &vehicle) const;
    // The vehicle's driver seat (`seat_driver`), else its first (vehicle_seats' errors).
    SeatRef driver_seat(const std::string &vehicle) const;
    // The seat a new animation document starts with (the last one set on any).
    const std::optional<SeatRef> &last_seat() const { return last_seat_; }
    // The game data's .wad files by name, sorted (listed once; empty without game data).
    const std::vector<std::string> &wads() const;
    // The stock root's listing (StockSource; model/browser.cpp): vz.wad's models and the world's
    // templates, read once and shared by every Browser (the window's, the asset pickers'); the
    // entries' override_file unset.
    const std::vector<BrowserEntry> &stock_entries() const;

    // The files of the assets including the fragment `file` (empty for an asset).
    std::vector<std::string> included_by(const std::string &file) const;

    // Opens `file` as a document, or returns the one already open. AssetError if it isn't an
    // asset file of the directory. A stock id (StockRef::id) opens the stock asset read-only
    // (AssetError without game data or if the game data has no such asset).
    Document &open(const std::string &file);
    Document *find(const std::string &file);
    // Closes a document. A dirty one: AssetError unless `discard` (then its layer is reverted,
    // so what other documents resolve no longer sees the edits; a new file never saved is
    // dropped, announced as Removed to the documents that resolved from it).
    void close(const std::string &file, bool discard = false);

    bool dirty() const;                           // any layer with unsaved edits
    std::vector<std::string> dirty_files() const;
    void save_all();

    // Creates the asset file `a` describes, in canonical form, and announces it (Created, affecting
    // the open documents that now resolve from it, as a layer change does: an `inherits` or
    // `include` naming it, a fragment it includes, the stock document it overrides); returns its
    // file. Checked first as discovery checks a file (AssetError: a taken name, a kind the
    // category doesn't hold, ...) and, with game data, as the build would: a model by resolving
    // it (an unknown parent), a template by writing it into the stock world. A derived template
    // or one from scratch (a name that isn't a stock Name, `inherits` another name or none) gets the
    // first free `id` of ours (NEW_TEMPLATE_IDS).
    // Not opened.
    std::string create(const NewAsset &a);

    // The stock ref of a `kind` asset named `name`, as the stock root lists it: a model's or an
    // animation's name or 8 hex digits as its hash's name-table name, else its hash's 8 hex digits
    // (one document per stock asset however it's named); a template's Name as is.
    StockRef stock_ref(const std::string &kind, const std::string &name) const;
    // Our in-place override of a stock asset (a `model` / `template` file of its name, `inherits`
    // = its name; a model's name or the 8 hex digits of its hash alike: assets::same_name), or ""
    // if there is none.
    std::string override_of(const StockRef &stock) const;
    // That override, created first (create: models/<name>.toml or templates/<name>.toml) if there
    // is none; its file.
    std::string create_override(const StockRef &stock);

    // The stock template database (loaded on first use); null without game data.
    const assets::World *world() const;
    // The world as the packager builds it: the stock one with every template asset written (built
    // on first use, again after a template layer changes); null without game data or if it
    // doesn't build (`world_error`).
    const assets::World *resolved_world() const;
    const std::string &world_error() const { return resolved_world_error_; }
    // The attachments (Attachment) of a model of that name hash with those nodes, from the
    // resolved world.
    std::vector<Attachment> attachments(std::uint32_t model, const std::vector<std::uint32_t> &nodes) const;
    // A template's Name in the resolved world ("" = none).
    std::string resolved_template_name(std::uint32_t id) const;

    // A game texture by name hash (vz.wad, then the other wads), read once and shared by every
    // tab; null if no wad holds it or it doesn't read.
    std::shared_ptr<const assets::Texture> texture(std::uint32_t hash) const;
    // A model to draw by name hash (an attached item): our model / rigid_model of that name as
    // built from the current layers, else the stock one (read once); null if there is none.
    std::shared_ptr<const assets::Preview> model_preview(std::uint32_t hash);
    // A seated rider (Attachment::clip): the model posed with the clip (at its middle: `mid`),
    // skinned on the CPU into a static mesh (rider space), and its seated pelvis; read once.
    // Null mesh if the model or clip isn't there.
    struct SeatedRider {
        std::shared_ptr<const assets::Preview> mesh;
        std::array<double, 3> pelvis{};
    };
    SeatedRider seated_rider(std::uint32_t model, std::uint32_t clip, bool mid);
    // Our model / rigid_model asset of that name hash, null if none.
    const assets::Asset *our_model(std::uint32_t hash) const;

    // Undo / redo per layer: a snapshot of the layer's data before each edit (set, reset, hardpoint
    // move, revert), up to 200; a new edit clears the redo steps. Announced as Edited, so every
    // document depending on the layer follows. The history is dropped when the file's document
    // closes.
    bool can_undo(const std::string &file) const;
    bool can_redo(const std::string &file) const;
    void undo(const std::string &file);
    void redo(const std::string &file);

    // Observers get every Change, synchronously, after the model is consistent again.
    int subscribe(Observer o);
    void unsubscribe(int id);

private:
    friend class Document;
    assets::Layer &layer_for(const std::string &file);
    const assets::Schema *schema_for(const std::string &kind) const;
    // A layer's data changed (or was saved, created, removed): refresh the documents depending on
    // it (resolving from it, a fragment whose includers changed; `resolving`: those that did
    // before a file went away), notify. `built`: the view of the changed document, already built
    // while checking the edit.
    void layer_changed(const std::string &file, Change::Type type, std::shared_ptr<const View> built = nullptr,
                       const std::set<Document *> &resolving = {});
    // A layer edited from `before` (an undo step), then layer_changed(Edited / Reverted).
    void edited(const std::string &file, Value before, Change::Type type = Change::Type::Edited,
                std::shared_ptr<const View> built = nullptr);
    void notify(const Change &c);
    // A document over our asset `name` of `kind`, else over the stock one, not opened (a look at
    // another asset: its nodes, its components).
    std::unique_ptr<Document> peek(const std::string &kind, const std::string &name);

    struct History {
        std::vector<Value> undo, redo;   // layer snapshots, the latest last
    };

    ProjectPaths paths_;
    std::unique_ptr<assets::Assets> assets_;
    assets::NameTable names_;
    std::set<std::uint32_t> stock_models_;
    std::map<std::uint32_t, std::string> stock_animations_;
    mutable std::map<std::uint32_t, std::shared_ptr<const assets::Animation>> animations_;
    mutable std::map<std::uint32_t, std::shared_ptr<const assets::AnimationTable>> animation_tables_;
    std::optional<SeatRef> last_seat_;
    // A stock AnimationTable by name hash (read once); AssetError if vz.wad has none.
    const assets::AnimationTable &animation_table(std::uint32_t hash) const;
    mutable std::optional<std::vector<std::string>> wads_;
    mutable std::shared_ptr<const std::vector<BrowserEntry>> stock_entries_;
    mutable std::map<std::uint32_t, std::string> template_names_;   // id -> Name (filled on first use)
    std::unique_ptr<assets::ModelSchema> model_schema_;
    mutable std::unique_ptr<assets::World> world_;
    mutable std::unique_ptr<assets::TemplateSchema> template_schema_;
    // the resolved world and what is read of it (resolved_world, attachments)
    struct WorldIndex {
        std::map<std::uint32_t, std::string> names;              // template id -> Name
        std::map<std::uint32_t, std::uint32_t> model_of;         // template id -> ModelName.Model
        std::map<std::uint32_t, std::vector<Attachment>> docks;  // RemoteHardpoint -> EquipmentDock rows
        std::map<std::uint32_t, std::vector<Attachment>> links;  // the owner's model -> link rows
        std::map<std::uint32_t, std::vector<Attachment>> seats;  // the vehicle's model -> its seats' riders
    };
    mutable std::unique_ptr<assets::World> resolved_world_;
    mutable std::unique_ptr<WorldIndex> world_index_;
    mutable std::string resolved_world_error_;
    mutable bool resolved_world_built_ = false;
    // the game data's wads, vz.wad first (opened on first use); the textures and stock item models read
    const std::vector<std::unique_ptr<assets::WadReader>> &game_wads() const;
    mutable std::vector<std::unique_ptr<assets::WadReader>> game_wads_;
    mutable bool game_wads_open_ = false;
    mutable std::map<std::uint32_t, std::shared_ptr<const assets::Texture>> textures_;
    std::map<std::uint32_t, std::shared_ptr<const assets::Preview>> stock_previews_;
    std::map<std::tuple<std::uint32_t, std::uint32_t, bool>, SeatedRider> seated_riders_;
    std::map<std::string, std::unique_ptr<assets::Layer>> layers_;
    std::map<std::string, History> history_;
    std::vector<std::unique_ptr<Document>> docs_;
    std::map<int, Observer> observers_;
    int next_observer_ = 1;
};

// Reads GAME_DIR from a launch.conf (`GAME_DIR="…"`); nullopt if absent.
std::optional<fs::path> game_dir_from_launch_conf(const fs::path &conf);

}  // namespace mc2vr::editor
