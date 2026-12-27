// Asset inheritance: one rule for every inheriting kind (docs/mod_assets.md "Inheritance").
// Keyed tables are deep-merged; any other value is a leaf replacing the one below it whole, arrays
// of rows included (ordered rows, e.g. a multi-row component: set as a whole). An asset resolves
// as layers: its parent resolved (`inherits`) -> each
// `include`d fragment -> `remove` -> its own keys. Every resolved key remembers the layer that set
// it (Source): the editor's inherited / overridden view, and the encoders write only what a layer
// above stock set.
//
// A kind plugs in a Schema: canon() maps an authored key to its canonical key and checks the
// value's shape, stock() gives the bottom layer, removable() says whether a key may be removed,
// rows() whether a key is an array of rows.
#pragma once

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "assets/common.hpp"
#include "assets/value.hpp"

namespace mc2vr::assets {

struct Asset;
class Assets;

struct InheritError : Error {
    using Error::Error;
};

// A canonical key: a string (component, field, row key, "materials") or a name hash.
struct Key {
    bool is_hash = false;
    std::uint32_t hash = 0;
    std::string str;
    static Key of(std::string s) { Key k; k.str = std::move(s); return k; }
    static Key of_hash(std::uint32_t h) { Key k; k.is_hash = true; k.hash = h; return k; }
    bool operator==(const Key &o) const { return is_hash == o.is_hash && (is_hash ? hash == o.hash : str == o.str); }
    bool operator<(const Key &o) const
    {
        if (is_hash != o.is_hash) return is_hash < o.is_hash;
        return is_hash ? hash < o.hash : str < o.str;
    }
    // For messages: the string, or the hash as 8 hex digits (as the asset files write an unknown name).
    std::string text() const { return is_hash ? hex8(hash) : str; }
};
using Path = std::vector<Key>;

// The layer a resolved key came from: a stock asset or one of our files.
struct Source {
    std::string label;   // "stock vz.wad:pmc_hum_jen", "rigs/player_gear.toml"
    bool stock = false;
};
using SourceRef = std::shared_ptr<const Source>;
inline SourceRef make_source(std::string label, bool stock = false)
{
    return std::make_shared<const Source>(Source{std::move(label), stock});
}

struct Table;

// A resolved table entry: a leaf (value + source) or a sub-table; `name` is the key as written.
struct Entry {
    Key key;
    std::string name;
    Value value;                    // leaf
    SourceRef source;               // leaf
    std::unique_ptr<Table> table;   // set: a table
    bool is_table() const { return table != nullptr; }
    Entry() = default;
    Entry(const Entry &o);
    Entry &operator=(const Entry &o);
    Entry(Entry &&) = default;
    Entry &operator=(Entry &&) = default;
};

// A resolved table: canonical key -> Table | Leaf in resolved order (inherited keys first, new keys
// in the order the layers add them). `rows`: an array of rows (keys "0", "1", ... in array order:
// the order is data, rows are written in it), replaced whole by a layer setting it.
struct Table {
    std::vector<Entry> items;
    SourceRef source;              // the layer that created the table (null: none)
    std::optional<Bytes> base;     // opaque data a stock layer attaches (a row's stock bytes)
    bool rows = false;

    Table() = default;
    explicit Table(SourceRef s, std::optional<Bytes> b = std::nullopt, bool r = false)
        : source(std::move(s)), base(std::move(b)), rows(r) {}

    const Entry *find(const Key &k) const;
    Entry *find(const Key &k);
    bool contains(const Key &k) const { return find(k) != nullptr; }
    const Table *table(const Key &k) const;
    // Set a leaf / sub-table; an existing key keeps its position (a dict's assignment).
    void set_leaf(const Key &k, std::string name, Value v, SourceRef src);
    Table &set_table(const Key &k, std::string name, Table t);
    void erase(const Key &k);
    // The key as written (else Key::text).
    std::string name(const Key &k) const;
    bool source_stock() const { return source && source->stock; }
    // Holds something a layer above stock set: the table itself or any key below it.
    bool touched() const;
};

// What a kind supplies to the resolver.
class Schema {
public:
    virtual ~Schema() = default;
    virtual std::string kind() const = 0;
    // Top-level fields that aren't content (besides kind / inherits / include / remove).
    virtual std::vector<std::string> meta() const { return {}; }
    // Whether an asset of this kind may have no `inherits`: a new asset from scratch, resolved from
    // nothing (its includes and own keys only).
    virtual bool from_scratch() const { return false; }
    // (canonical key, display name) of `key` under the canonical `path`; InheritError on an unknown
    // key or a value of the wrong shape. `value` null = no value to check.
    virtual std::pair<Key, std::string> canon(const Path &path, const std::string &key, const Value *value) const = 0;
    // The stock asset `name` as a Table (every key's source a stock Source).
    virtual Table stock(const std::string &name, const Asset &asset) const = 0;
    // nullopt if the canonical `path` may be removed, else the reason it can't.
    virtual std::optional<std::string> removable(const Path &) const { return std::nullopt; }
    // Whether the key at the canonical `path` is an array of rows (tables).
    virtual bool rows(const Path &) const { return false; }
    // A comment line under a table's header in dumps (e.g. opaque stock rows).
    virtual std::optional<std::string> describe(const std::vector<std::string> &, const Table &) const { return std::nullopt; }
};

// An authored TOML table as a Table of canonical keys (`shown`: the path as written, formatted
// segments, for messages).
Table layer(const Value &d, const SourceRef &source, const Schema &schema, const Path &path = {},
            const std::vector<std::string> &shown = {});
// Deep merge `src` over `dst` (in place): keyed tables merge key by key, anything else (leaves,
// arrays of rows) replaces.
void merge(Table &dst, const Table &src);
// A `remove` entry (TOML dotted-key syntax) as its segments.
std::vector<std::string> parse_path(const std::string &s);
// Delete the inherited key `entry` from `dst`.
void remove(Table &dst, const std::string &entry, const Schema &schema);
// An asset's or fragment's content keys (its fields minus kind, inherits, include, remove and the
// kind's meta fields). `schema` null: no meta fields.
Value content(const Asset &a, const Schema *schema);
// The resolved Table of an inheriting asset: parent (none: from scratch, where the schema allows it),
// includes, remove, own keys.
Table resolve(const Asset &a, const Schema &schema, const Assets &assets, std::vector<std::string> stack = {});
// The resolved table as TOML, each key's layer in a trailing comment; arrays of rows as `[[h]]`
// tables (as inherit.dump).
std::string dump(const Table &t, const Schema *describe = nullptr, const std::vector<std::string> &header = {});

std::string fmt_path(const Path &path, const std::string *last = nullptr);

}  // namespace mc2vr::assets
