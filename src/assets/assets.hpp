// The asset files (docs/mod_assets.md "Asset files", the schema): discovery of
// assets/{components,models,rigs,templates,scripts}/**/*.toml, fragments, package.toml, the rigid_model kind
// (materials, scale, the .glb) and the reverse lookups an editor needs.
#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "assets/common.hpp"
#include "assets/rigid.hpp"
#include "assets/rigs.hpp"
#include "assets/value.hpp"

namespace mc2vr::assets {

struct AssetError : Error {
    using Error::Error;
};

namespace fs = std::filesystem;

// An engine name as a file stem and back (docs/mod_assets.md "Identifiers"): the characters a file
// name can't hold (on Linux or Windows: / \ : * ? " < > | and control characters) and `%` itself
// become `%XX` (two upper-case hex digits); decoding turns every `%XX` back. "4 Seat Car w/Gunner"
// <-> "4 Seat Car w%2FGunner".
std::string file_stem_of(const std::string &name);
std::string name_of_stem(const std::string &stem);

// One asset file: an asset (an engine name) or a fragment ("rigs/player_gear").
struct Asset {
    std::string name;   // the file's stem decoded (an asset's engine name: name_of_stem) / its path without .toml (a fragment)
    std::string file;   // relative to the assets directory, '/'-separated: "models/pmc_hum_jen.toml"
    fs::path dir;       // the file's directory (sources are relative to it)
    Value data;         // the file's TOML table, keys sorted
    std::string kind() const;
    const Value *get(std::string_view key) const { return data.get(key); }
};

// The category directories in build order, and the kinds each holds (fragments in any of them);
// a category's subfolders hold the same kinds (organisation only).
struct Category {
    const char *dir;
    std::vector<std::string> kinds;
};
extern const std::vector<Category> CATEGORIES;
// The asset kinds (docs/mod_assets.md "Asset files") and their inheritance rules: whether a kind
// inherits (`inherits` / `include` / `remove`, resolved by its Schema), whether its keys can be
// removed (`remove`; Schema::removable has the per-key reason), the kind a fragment merges into.
struct KindInfo {
    std::string name;
    bool inherits = false;
    bool removes = false;      // `remove` is built for it (a model's isn't: index remapping)
    std::string fragment_of;   // a fragment kind: the inheriting kind it merges into
};
extern const std::vector<KindInfo> KINDS;
// The kind's rules, or null for an unknown kind.
const KindInfo *kind_info(const std::string &kind);
// Whether assets of the kind inherit (model, template).
bool inherits(const std::string &kind);
// The kinds a category directory holds: its own, then the two fragment kinds.
std::vector<std::string> category_kinds(const Category &cat);
// fragment kind -> the inheriting kind it merges into ("model_fragment" -> "model"); empty if not one.
std::string fragment_target(const std::string &kind);
inline const char *DEFAULT_BLOCK = "blocks\\MC2VR\\mc2vr_P000_Q3.block";

// Reads a TOML file as a Value table (keys sorted); AssetError on a syntax error.
Value load_toml(const fs::path &path);
// Parses TOML text (for tests and the editor).
Value parse_toml(const std::string &text, const std::string &name = "<string>");

// A rigid model ready to build: engine name, mesh, serialized materials (in canonical key order),
// and the asset's `[nodes.<name>]` hardpoints (offsets scaled with the model's `scale`; `parent`
// the model's one node unless another of them).
struct RigidModelSpec {
    std::string name;
    RigidMesh mesh;
    std::vector<Bytes> materials;
    std::vector<rigs::Hardpoint> hardpoints;
};
// build_model + the spec's hardpoints appended (AssetError on a bad parent).
Model build_rigid(const RigidModelSpec &spec);

class Assets {
public:
    explicit Assets(const fs::path &root);

    const fs::path &dir() const { return dir_; }
    const std::string &block() const { return block_; }
    const std::vector<Asset> &assets() const { return assets_; }
    const std::vector<Asset> &fragments() const { return fragments_; }   // discovery order
    const Asset *find_fragment(const std::string &path) const;           // "rigs/player_gear"
    // The asset or fragment read from `file` ("rigs/player_gear.toml"), or null.
    const Asset *by_file(const std::string &file) const;
    // Replaces the in-memory TOML of the asset or fragment read from `file`: an editor's unsaved
    // layer, which resolving and building then see. Its kind can't change (AssetError).
    void set_data(const std::string &file, Value data);
    // A new asset file not on disk yet ("templates/My Thing.toml", also in a category's subfolder;
    // an editor's new layer), checked as discovery checks a file (category, kind, fields, a free
    // name); AssetError if it isn't valid or the file exists. Saving it (Layer::save) writes the file.
    const Asset &add(const std::string &file, Value data);
    // Forgets the asset or fragment read from `file` (a new layer dropped unsaved); the file on
    // disk is untouched. False if none.
    bool remove(const std::string &file);

    // Every file the asset set is read from (package.toml, the asset files, the fragments).
    std::vector<fs::path> files() const;
    // The .blend sources of the rigid models (each once).
    std::vector<fs::path> sources() const;
    // (module name, source path) of the script assets; the name lowercase.
    std::vector<std::pair<std::string, fs::path>> scripts() const;
    // Every rigid model with its mesh from <glb_dir>/<source stem>.glb.
    std::vector<RigidModelSpec> models(const fs::path &glb_dir, const std::optional<fs::path> &game_data) const;
    // One rigid_model asset's model, as models() builds it.
    RigidModelSpec model(const Asset &a, const fs::path &glb_dir, const std::optional<fs::path> &game_data) const;
    // The engine names of the rigid models (each asset's name).
    std::vector<std::string> model_names() const;
    std::vector<const Asset *> overrides() const;   // kind = "model"
    std::vector<const Asset *> templates() const;   // kind = "template"
    // Our asset of that engine name and kind (`same_name`), or null.
    const Asset *find(const std::string &name, const std::string &kind) const;
    // The fragment an `include` entry names, for an asset of `kind` (AssetError if wrong).
    const Asset &fragment(const std::string &path, const std::string &kind, const std::string &at) const;
    // The assets whose `include` names the fragment `path`, by file name.
    std::vector<const Asset *> included_by(const std::string &path) const;
    // Every fragment validated on its own against its target kind's schema.
    void check_fragments(const std::optional<fs::path> &game_data) const;
    // An overridden stock model's (or the world's) own block path for quality `q`, next to the
    // package's block: <dir>\<name>_P00<3-q>_Q<q>.block, as the stock blocks are named.
    std::string override_block(const std::string &name, int q = 3) const;

private:
    // Checks one asset file's data (`rel` in `cat`) and adds it.
    const Asset &insert(const Category &cat, const std::string &rel, Value data);
    fs::path dir_;
    std::string block_;
    std::vector<Asset> assets_;
    std::vector<Asset> fragments_;
};

// Whether two engine names of an asset of `kind` name the same asset: a template by its Name
// (8 hex digits there are a template id, not a hash), any other kind by `hash_of` (a name and the
// 8 hex digits of its hash are one asset).
bool same_name(const std::string &kind, const std::string &a, const std::string &b);
// A rigid_model's uniform scale (`scale`, default 1; mesh and `[nodes.*]` offsets); AssetError on an
// unknown top-level key.
double rigid_scale(const Asset &a);
// The serialized PgMaterial of a rigid_model's [materials.<key>] (named <key>).
Bytes material(const std::string &key, const Value &e, const std::optional<fs::path> &game_data);
// A name hash from a TOML value: a name / 8 hex digits (string) or an integer.
std::uint32_t hash_value(const Value &v);
// "<file>" / "<file> [<sub>]" for messages.
std::string where(const Asset &a, const std::string &sub = {});

}  // namespace mc2vr::assets
