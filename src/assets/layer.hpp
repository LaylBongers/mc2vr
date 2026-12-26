// One layer of an asset under edit: a single asset file's authored keys (docs/editor.md). An editor
// edits a layer, never the resolved result: setting a key here overrides what the layers below give
// (stock, the parent, included fragments), and resolving shows the effect at once because the
// layer's data is pushed into the in-memory Assets. Saving writes the file in the canonical form
// (toml_writer.hpp).
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "assets/assets.hpp"

namespace mc2vr::assets {

// A key path as written in the file: {"nodes", "HP_BeltSecondary", "offset"}.
using KeyPath = std::vector<std::string>;

// The value at `path` (nullptr if absent or if the path crosses a non-table).
const Value *value_at(const Value &root, const KeyPath &path);
// Sets the value at `path`, creating missing tables on the way (ValueError if the path crosses a
// value that isn't a table).
void set_value_at(Value &root, const KeyPath &path, Value v);
// Removes the key at `path` (tables it leaves empty stay: an empty table can be data, e.g. a
// fieldless template component). False if it wasn't there.
bool erase_value_at(Value &root, const KeyPath &path);

// `root` written to `path` in canonical form, through a temporary file renamed over it.
void save_toml(const fs::path &path, const Value &root);

// Dirty state is a comparison with a baseline, the data last loaded or saved (`identical`, after
// sorting): editing a value back to what the file holds clears it. A layer of a new asset
// (Assets::add) has no baseline until its first save: dirty, and nothing to revert to.
class Layer {
public:
    // The asset or fragment of `file` ("rigs/player_gear.toml"), read from disk or added in memory
    // (Assets::add: a new file, written by the first save); AssetError if none.
    Layer(Assets &assets, std::string file);

    const std::string &file() const { return file_; }
    const Asset &asset() const;
    fs::path path() const { return assets_->dir() / file_; }
    const Value &data() const { return data_; }
    bool dirty() const { return dirty_; }
    // False for a new asset's layer until it is saved.
    bool on_disk() const { return baseline_.has_value(); }

    const Value *get(const KeyPath &path) const { return value_at(data_, path); }
    // Edits apply to the in-memory Assets at once (resolving sees them); the file is untouched until save().
    void set(const KeyPath &path, Value v);
    bool erase(const KeyPath &path);
    // Replaces the whole layer (an undo / redo step, a refused edit rolled back); the kind must stay.
    void replace(Value data);

    std::string text() const;   // the canonical TOML of the layer
    // Writes the file (creating its directory); the written text parses back identical to the
    // layer (checked, Error if not). The written data becomes the baseline.
    void save();
    // Back to the file's content on disk (the new baseline); AssetError for a layer never saved.
    void revert();

private:
    void commit(Value next);   // into the Assets, then data_ and dirty_
    Assets *assets_;
    std::string file_;
    Value data_;
    std::optional<Value> baseline_;   // sorted
    bool dirty_ = false;
};

}  // namespace mc2vr::assets
