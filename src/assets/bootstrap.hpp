// The bootstrap generators' file writes (docs/mod_assets.md "Bootstrap generators": fit-seats,
// fit-weapons): they fill in data that would otherwise be authored by hand, into ordinary asset
// files. By default only what is missing is added (a file that doesn't exist, a key or row a file
// doesn't have); a value a file holds is never replaced, so a later run can't undo a hand edit.
// `force` re-derives: the values the generator owns are overwritten.
#pragma once

#include <string>
#include <vector>

#include "assets/assets.hpp"

namespace mc2vr::assets::bootstrap {

// One asset file a generator fills in.
struct Edit {
    std::string file;   // relative to the assets directory: the asset's file (file_for)
    Value header;       // a created file's own keys (kind, inherits): never merged into an existing file
    Value keys;         // the generator's keys (a table): tables merged key by key, the rest leaves
    // A row array (a multi-row component) the generator owns one row of: where the file lacks
    // `rows`, it is created as `base` + `row`; else `row` is appended unless a row with the same
    // `match` field exists (force: that row replaced). Unused if `rows` is empty.
    std::string rows;
    std::vector<Value> base;
    Value row;
    std::string match;
};

// What a run did (or would do) to the files.
struct Tally {
    int created = 0, added = 0, forced = 0, left = 0;
    std::vector<std::string> lines;   // "created <file>", "added <file>: <keys>", "forced <file>: <keys>"
    std::string summary(bool write) const;
};

// The file of our asset of that name and kind wherever it lives, else `<dir>/<file stem>.toml`.
std::string file_for(const Assets &assets, const std::string &name, const std::string &kind, const std::string &dir);

// Applies the edits (saved in canonical form only with `write`; otherwise only tallied).
Tally apply(const fs::path &assets_dir, const std::vector<Edit> &edits, bool force, bool write);

}  // namespace mc2vr::assets::bootstrap
