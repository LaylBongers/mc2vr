// The name dictionary: engine names by name hash, merged from every source we have (the repo's
// name tables, the stock data, our asset files, the exe's strings; docs/asset_library.md "Names").
// Shown wherever a stock hash is: "name (HASH)" once a name is known.
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>

namespace mc2vr::assets {

class NameTable {
public:
    // A name hashed with name_hash; the first name added for a hash wins (add the surest first).
    void add(std::string_view name);
    void add(std::uint32_t hash, std::string name);
    void add_all(const std::map<std::uint32_t, std::string> &names);
    // Reads a name table: a `.csv` with a `name` column (data/material_names.csv), else one name
    // per line ('#' starts a comment; a leading '!' marks a confirmed name, read the same). Nothing
    // if the file isn't there.
    void read(const std::filesystem::path &file);

    const std::string *find(std::uint32_t hash) const;
    // "name (HASH)", or "HASH" if the name is unknown.
    std::string label(std::uint32_t hash) const;
    // A value shown: 8 hex digits with a known name -> label; anything else as it is.
    std::string label(std::string_view text) const;
    const std::map<std::uint32_t, std::string> &map() const { return names_; }

private:
    std::map<std::uint32_t, std::string> names_;
};

}  // namespace mc2vr::assets
