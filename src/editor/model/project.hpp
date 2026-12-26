// The editor's app model (docs/editor.md): everything the GTK front end shows and does, without
// GTK: the GTK code stays thin. A Project is the asset directory (+ the game data for stock parents)
// and the set of open documents (one per tab). A Document edits one layer (asset file); its
// properties are the resolved asset with each key's provenance, its view the model the packager
// would build from the current (unsaved) layers. A stock asset (a StockRef) opens as a read-only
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
#include <vector>

#include "assets/assets.hpp"
#include "assets/inherit.hpp"
#include "assets/layer.hpp"
#include "assets/names.hpp"
#include "assets/preview.hpp"

namespace mc2vr::assets {
class ModelSchema;
class TemplateSchema;
class World;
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

// One row of the properties panel: the resolved tree flattened depth-first.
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
    bool editable = false;   // can be set in the document's layer from the panel
    bool overridden = false; // a table: holds a key set above stock (shown expanded)
};

// The rows shown for a filter (case-insensitive substring of the dotted key path or the value):
// the matching rows and their ancestors, in order; all rows for an empty filter.
std::vector<PropertyRow> filter_properties(const std::vector<PropertyRow> &rows, const std::string &filter);
// "nodes.HP_BeltSecondary.offset"
std::string join_path(const KeyPath &path);

// A record (new HIER node) of the document's layer.
struct Record {
    std::string name;
    std::string parent;
    std::array<double, 3> offset{0, 0, 0};
    std::array<double, 3> rotation{0, 0, 0};
};

// What a viewport draws. Immutable once published (shared with the viewports); a transform
// preview publishes a new View sharing the mesh. The selection isn't part of it (the viewport
// draws the document's selected record: View::node_of).
struct View {
    std::string label;                    // "pmc_hum_chris (preview of rigs/player_gear.toml)"
    std::string error;                    // why there is nothing to draw (no game data, a build error)
    std::shared_ptr<const assets::Preview> mesh;   // the built model (never null; empty on error)
    std::vector<assets::PreviewNode> nodes;        // the skeleton drawn: the built rest, or a preview's
    std::vector<std::string> node_names;  // per node: its name, else 8 hex digits
    std::vector<int> records;             // node indices of the layer's records
    std::vector<std::string> record_names;   // their names (parallel to records)
    int node_of(const std::string &record) const;   // the record's node index, -1 if not drawn
    // The node a selection names: a record's, else the last node of that name (node_names); -1.
    int node_named(const std::string &name) const;
};

// A stock asset of the game data, shown read-only: a Model of vz.wad (by name, or 8 hex digits
// where the name is unknown) or a template of the `world` database (by its Name). Its document id
// is "stock:<kind>/<name>".
struct StockRef {
    std::string kind;   // "model" / "template"
    std::string name;
    std::string id() const { return "stock:" + kind + "/" + name; }
    // The ref of a stock document id; nullopt for anything else (an asset file).
    static std::optional<StockRef> parse(const std::string &id);
};

class Project;

// One open asset file (a tab): its layer, the fragment's preview host, the selected record, the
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

    // The resolved asset (a fragment: its host's) with provenance; empty and error() set if it
    // doesn't resolve. Rows of kinds that don't inherit (rigid_model, script) are the file's keys.
    std::vector<PropertyRow> properties() const;
    const std::string &error() const { return error_; }

    // Sets a leaf of the layer from inline TOML text (`[0.1, 0, 0]`, `"Bone_Hips"`, `1.5`). The
    // edit is checked by resolving (and building the view of a model); if that fails the layer is
    // left unchanged and the error thrown.
    void set_property(const KeyPath &path, const std::string &toml_text);
    // Removes the layer's key (falls back to what the layers below give).
    void reset_property(const KeyPath &path);

    // The records (`[nodes.<name>]`) the layer defines, by name.
    std::vector<Record> records() const;
    std::optional<Record> record(const std::string &name) const;
    // Writes a record's offset / rotation into the layer: only the components that changed (an
    // unchanged component keeps its authored value and type).
    void set_record(const std::string &name, const std::array<double, 3> &offset, const std::array<double, 3> &rotation);
    // The selection ("" = none): one of the layer's records, or any node of the view by name
    // (View::node_named; picked in the viewport to inspect it, not editable). Announced as a
    // Selection change (no rebuild). A selected record that an edit removes falls back to the first
    // record; a selected node stays selected.
    void select_record(const std::string &name);
    const std::string &selected_record() const { return selected_; }

    // The cheap path of a transform drag (a gizmo): moves the record's node, and the records
    // parented below it, in the cached view only: no layer change, no rebuild, announced as a
    // Preview change of this document. The drag's end commits with set_record (a full rebuild).
    // False (nothing moved) if no built view draws the record.
    bool preview_record(const std::string &name, const std::array<double, 3> &offset, const std::array<double, 3> &rotation);
    // The values of the last preview_record the view shows (nullopt once the view is rebuilt).
    const std::optional<Record> &previewed() const { return previewed_; }

    // The model to draw, rebuilt (lazily) after a change of any layer it resolves from.
    std::shared_ptr<const View> view();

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

private:
    friend class Project;
    const assets::Asset &asset() const;   // the layer's asset; a stock document's stand-in
    // "pmc_hum_chris (preview of rigs/player_gear.toml)", "pmc_hum_jen (stock)"
    std::string view_label(const assets::Asset &target) const;
    void require_editable() const;
    // A leaf row's display (hashes named) and link (the asset its value references).
    void annotate(PropertyRow &r, const Value &v) const;
    const assets::Asset *target() const;   // the asset that resolves: the document's own or the host
    assets::Table resolve_target() const;
    std::shared_ptr<View> build_view() const;
    // The view of a built model (the node names, the records found).
    std::shared_ptr<View> view_of(const assets::Model &model, const std::vector<assets::Model> &split = {}) const;
    void invalidate();

    Project *project_;
    assets::Layer *layer_ = nullptr;
    std::optional<StockRef> stock_;
    assets::Asset stock_asset_;            // a stock document's {name, file = its id, kind}
    std::string host_;
    std::vector<std::string> hosts_;       // included_by() when last checked
    std::string selected_;
    bool selected_node_ = false;           // the selection is a node, not one of the layer's records
    std::optional<Record> previewed_;
    mutable std::string error_;
    std::shared_ptr<const View> view_;
};

// A change announced to the observers.
struct Change {
    enum class Type {
        Edited,     // a layer's data changed (set, reset, record move, undo / redo)
        Saved,      // a layer written (its data unchanged)
        Reverted,   // a layer back to the file on disk
        Created,    // a new asset file (Project::create): the asset set changed
        View,       // one document's own view state changed (its preview host): rebuilt
        Selection,  // one document's selected record (no rebuild)
        Preview,    // one document's view moved by preview_record (no rebuild, the layer unchanged)
        Opened,
        Closed,
        Focused,
    };
    Type type;
    std::string file;                   // the layer / document concerned
    std::vector<std::string> affected;  // open documents whose resolved view or state changed
};
using Observer = std::function<void(const Change &)>;

// A new asset file: `<category>/<name>.toml` holding `kind` (and `inherits` if set).
struct NewAsset {
    std::string category;   // a category directory: models, rigs, templates, scripts
    std::string kind;       // one the category holds (assets::category_kinds)
    std::string name;       // the file's stem: the engine name (a fragment: any name)
    std::string inherits;   // the parent's engine name (model / template), "" = none
    std::string file() const { return category + "/" + name + ".toml"; }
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
    // vz.wad's Models by hash (with game data).
    const std::set<std::uint32_t> &stock_models() const { return stock_models_; }

    // The files of the assets including the fragment `file` (empty for an asset).
    std::vector<std::string> included_by(const std::string &file) const;

    // Opens `file` as a document, or returns (and focuses) the one already open. AssetError if
    // it isn't an asset file of the directory. A stock id (StockRef::id) opens the stock asset
    // read-only (AssetError without game data or if the game data has no such asset).
    Document &open(const std::string &file);
    Document *find(const std::string &file);
    std::vector<Document *> documents() const;    // in opening order
    Document *current() const { return current_; }
    void focus(const std::string &file);
    // Closes a document. A dirty one: AssetError unless `discard` (then its layer is reverted,
    // so what other documents resolve no longer sees the edits).
    void close(const std::string &file, bool discard = false);

    bool dirty() const;                           // any layer with unsaved edits
    std::vector<std::string> dirty_files() const;
    void save_all();

    // Creates the asset file `a` describes, in canonical form, and announces it (Created; the open
    // stock document it overrides, if any, is affected); returns its file. Checked first as discovery checks a file (AssetError: a taken name, a kind the
    // category doesn't hold, ...) and, with game data, as the build would: a model by resolving
    // it (an unknown parent), a template by writing it into the stock world. A derived template
    // (`inherits` set, a name that isn't a stock Name) gets the first free `id` from 8000F000.
    // Not opened.
    std::string create(const NewAsset &a);

    // Our in-place override of a stock asset (a `model` / `template` file of its name, `inherits`
    // = its name), or "" if there is none.
    std::string override_of(const StockRef &stock) const;
    // That override, created first (create: models/<name>.toml or templates/<name>.toml) if there
    // is none; its file.
    std::string create_override(const StockRef &stock);

    // The stock template database (loaded on first use); null without game data.
    const assets::World *world() const;

    // Undo / redo per layer: a snapshot of the layer's data before each edit (set, reset, record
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
    // A layer's data changed (or was saved): refresh the documents depending on it, notify.
    // `built`: the view of the changed document, already built while checking the edit.
    void layer_changed(const std::string &file, Change::Type type, std::shared_ptr<const View> built = nullptr);
    // A layer edited from `before` (an undo step), then layer_changed(Edited / Reverted).
    void edited(const std::string &file, Value before, Change::Type type = Change::Type::Edited,
                std::shared_ptr<const View> built = nullptr);
    void notify(const Change &c);

    struct History {
        std::vector<Value> undo, redo;   // layer snapshots, the latest last
    };

    ProjectPaths paths_;
    std::unique_ptr<assets::Assets> assets_;
    assets::NameTable names_;
    std::set<std::uint32_t> stock_models_;
    mutable std::map<std::uint32_t, std::string> template_names_;   // id -> Name (filled on first use)
    std::unique_ptr<assets::ModelSchema> model_schema_;
    mutable std::unique_ptr<assets::World> world_;
    mutable std::unique_ptr<assets::TemplateSchema> template_schema_;
    std::map<std::string, std::unique_ptr<assets::Layer>> layers_;
    std::map<std::string, History> history_;
    std::vector<std::unique_ptr<Document>> docs_;
    Document *current_ = nullptr;
    std::map<int, Observer> observers_;
    int next_observer_ = 1;
};

// Reads GAME_DIR from a launch.conf (`GAME_DIR="…"`); nullopt if absent.
std::optional<fs::path> game_dir_from_launch_conf(const fs::path &conf);

}  // namespace mc2vr::editor
