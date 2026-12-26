// The editor's app model (docs/editor.md): everything the GTK front end shows and does, without
// GTK, so it can be tested. A Project is the asset directory (+ the game data for stock parents)
// and the set of open documents (one per tab). A Document edits one layer (asset file); its
// properties are the resolved asset with each key's provenance, its view the model the packager
// would build from the current (unsaved) layers. Layer changes are announced to observers with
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
    Origin origin = Origin::Stock;
    std::string source;      // the layer label ("stock vz.wad:pmc_hum_jen", "rigs/player_gear.toml")
    bool editable = false;   // can be set in the document's layer from the panel
    bool overridden = false; // a table: holds a key set above stock (shown expanded)
};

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
};

class Project;

// One open asset file (a tab): its layer, the fragment's preview host, the selected record, the
// cached view. Unsaved edits live in the layer (in memory, part of what resolves for every
// document) until saved or reverted.
class Document {
public:
    Document(Project &project, assets::Layer &layer);

    const std::string &file() const;
    const assets::Layer &layer() const { return *layer_; }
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
    // The selected record ("" = none): announced as a Selection change (no rebuild).
    void select_record(const std::string &name);
    const std::string &selected_record() const { return selected_; }

    // The cheap path of a transform drag (a gizmo): moves the record's node, and the records
    // parented below it, in the cached view only: no layer change, no rebuild, announced as a
    // Preview change of this document. The drag's end commits with set_record (a full rebuild).
    // False (nothing moved) if no built view draws the record.
    bool preview_record(const std::string &name, const std::array<double, 3> &offset, const std::array<double, 3> &rotation);

    // The model to draw, rebuilt (lazily) after a change of any layer it resolves from.
    std::shared_ptr<const View> view();

    // The asset files this document resolves from: its own, the host's (a fragment), the
    // includes and our parents. An edit of one of them changes what it shows.
    std::set<std::string> depends_on() const;

    void save();
    void revert();

private:
    friend class Project;
    const assets::Asset *target() const;   // the asset that resolves: the document's own or the host
    assets::Table resolve_target() const;
    std::shared_ptr<View> build_view() const;
    // The view of a built model (the node names, the records found).
    std::shared_ptr<View> view_of(const assets::Model &model) const;
    void invalidate();

    Project *project_;
    assets::Layer *layer_;
    std::string host_;
    std::vector<std::string> hosts_;       // included_by() when last checked
    std::string selected_;
    mutable std::string error_;
    std::shared_ptr<const View> view_;
};

// A change announced to the observers.
struct Change {
    enum class Type {
        Edited,     // a layer's data changed (set, reset, record move, replace)
        Saved,      // a layer written (its data unchanged)
        Reverted,   // a layer back to the file on disk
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

class Project {
public:
    explicit Project(ProjectPaths paths);
    ~Project();

    const ProjectPaths &paths() const { return paths_; }
    const assets::Assets &assets() const { return *assets_; }
    // Engine names by hash (from the exe, with game data).
    const std::map<std::uint32_t, std::string> &names() const { return names_; }

    // The files of the assets including the fragment `file` (empty for an asset).
    std::vector<std::string> included_by(const std::string &file) const;

    // Opens `file` as a document, or returns (and focuses) the one already open. AssetError if
    // it isn't an asset file of the directory.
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
    void notify(const Change &c);

    ProjectPaths paths_;
    std::unique_ptr<assets::Assets> assets_;
    std::map<std::uint32_t, std::string> names_;
    std::unique_ptr<assets::ModelSchema> model_schema_;
    mutable std::unique_ptr<assets::World> world_;
    mutable std::unique_ptr<assets::TemplateSchema> template_schema_;
    std::map<std::string, std::unique_ptr<assets::Layer>> layers_;
    std::vector<std::unique_ptr<Document>> docs_;
    Document *current_ = nullptr;
    std::map<int, Observer> observers_;
    int next_observer_ = 1;
};

// Reads GAME_DIR from a launch.conf (`GAME_DIR="…"`); nullopt if absent.
std::optional<fs::path> game_dir_from_launch_conf(const fs::path &conf);

}  // namespace mc2vr::editor
