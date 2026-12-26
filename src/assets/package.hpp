// The package build (the reference's `build` command, __main__.py cmd_build) and the read-back
// checks (`verify`), as library calls: the packager CLI wraps them, the launcher will call
// build_package with the user's game data to make the client-side patches.
#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "assets/assets.hpp"

namespace mc2vr::assets {

struct BuildOptions {
    fs::path glb_dir;      // the exported <source stem>.glb files
    fs::path script_dir;   // the compiled <module>.luac files
    std::optional<fs::path> game_data;   // <GAME_DIR>/data: stock model and template overrides (skipped without)
};

struct BuildOutput {
    Bytes wad;
    std::vector<std::pair<std::string, Bytes>> files;   // per-model files: "<name>.model", "world.tdb"
    int models = 0, scripts = 0, overrides = 0;
    bool world = false;
    std::vector<std::string> messages;   // notes (e.g. what was skipped without game data)
    std::string summary(const std::string &out_path, const std::string &model_dir) const;
};

// The mod's wad from an asset set: rigid models and scripts in the package's block, each
// overridden stock model in a block of its own, then the patched `world` (docs/mod_assets.md).
BuildOutput build_package(const Assets &assets, const BuildOptions &opt);

// Name hash -> string for every printable run in the exe (fields and nodes have no names in the
// data; the exe's strings name most of them). Empty if the exe isn't there.
std::map<std::uint32_t, std::string> exe_names(const fs::path &exe);

// Reads a wad back (ours or stock): header, INDX, ASET, blocks, every UCFX CSUM, every Model's
// re-serialization; `names` (hash -> our model names) adds each named model's geometry check.
// Returns the report lines; throws FormatError on a failed check.
std::vector<std::string> verify_wad(const std::string &path, const std::map<std::uint32_t, std::string> &names, bool quiet);

}  // namespace mc2vr::assets
