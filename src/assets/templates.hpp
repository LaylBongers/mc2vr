// The template database `world` (the one TDB; docs/reverse_engineering/tdb_format.md) and the
// `template` kind (docs/mod_assets.md "template"): COMP row groups, flgt / flgs,
// UNIQ, the Name lookup, the inheritance schema of template keys and the writer that applies
// template assets to a copy of the stock world.
#pragma once

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "assets/assets.hpp"
#include "assets/components.hpp"
#include "assets/inherit.hpp"
#include "assets/ucfx.hpp"

namespace mc2vr::assets {

struct TemplateError : Error {
    using Error::Error;
};

inline const std::uint32_t TYPE_TDB = 0x5647C35D;   // name_hash("TDB")
inline const std::uint32_t WORLD = 0x50075B3B;      // name_hash("world")
inline const std::uint32_t ASSET_CLASS_TDB = 17;    // the stock world's ASET class
// A link component's child template (info flag bit 0: PhysicalLink, EquipmentLink, SeatLink, ...):
// the type-6 field at row offset 0, its engine name unknown; the asset files call it `child`.
inline const std::uint32_t LINK_CHILD = 0x54704554;
inline const char *const LINK_CHILD_NAME = "child";
// Our new templates' ids (derived or from scratch): 8000F000..8FFFFFFF, negative and above every
// stock one (the editor's New asset takes the first free one).
inline constexpr std::uint32_t NEW_TEMPLATE_IDS[2] = {0x8000F000u, 0x90000000u};

// A COMP chunk: info {name, hash, schema version, row count, flags}, schm, data = row groups
// {u32 n, n template ids, one row}; info's row count = the number of groups.
struct Comp {
    struct Field {
        std::uint32_t type, hash, zero, offset;   // offset >> 24: bitfield width << 24 | bit << 16 | byte
        std::uint32_t width() const { return offset >> 24; }   // a bitfield's width in bits; 0: not a bitfield
        std::uint32_t bit() const { return width() ? (offset >> 16) & 0xFF : 0; }
        std::uint32_t byte() const { return width() ? offset & 0xFFFF : offset; }
        // The row order: byte offset, then bit.
        std::uint64_t order() const { return (std::uint64_t(byte()) << 8) | bit(); }
    };
    struct Group {
        std::vector<std::uint32_t> ids;
        Bytes row;
    };
    std::size_t root = 0;   // index of the COMP chunk in World::roots
    std::string name;
    std::uint32_t hash = 0, version = 0, nrows = 0, flags = 0;
    std::uint32_t row_size = 0;
    std::vector<Field> fields;
    bool opaque = false;   // Name / NetCategoryInfo: rows carried raw
    std::vector<Group> groups;
    bool dirty = false;
    // One of the mod's own component types (its `component` asset, components.hpp), else null: its
    // field names, value checks and new rows' defaults come from the definition (the exe's strings
    // don't hold them).
    std::shared_ptr<const ComponentDef> mod;

    // A link component: each row carries a child template (LINK_CHILD).
    bool link() const { return flags & 1; }
    // The schm field of a name hash, or null.
    const Field *field(std::uint32_t hash) const;
    // The field hash of an authored field name: `child` in a link component, else the name's hash
    // (or 8 hex digits).
    std::uint32_t field_hash(std::string_view key) const;
    // The field's name in asset files and dumps: `child`, else `names`' name of the hash, else 8 hex digits.
    std::string field_name(std::uint32_t hash, const std::map<std::uint32_t, std::string> &names) const;
    std::vector<Bytes> rows(std::uint32_t tid) const;
    // The template's rows replaced: its id leaves every group (an emptied group is dropped), then
    // one single-id group per row is appended.
    void set_rows(std::uint32_t tid, const std::vector<Bytes> &rows);
    // {field hash: value} of a fixed-size row (a short row reads zero-padded), in schm order.
    std::vector<std::pair<std::uint32_t, Value>> decode(const Bytes &row) const;
    // Writes field `h` = authored value `v` into `row` (ValueError on a value of the wrong shape).
    void put(Bytes &row, std::uint32_t h, const Value &v) const;
};

// An enum type of the TDB `enum` chunk (docs/reverse_engineering/tdb_format.md "Enums"): the
// values an enum-valued field (schm type 9) holds; some enums' values are name hashes.
struct EnumType {
    struct Item {
        std::string name;
        std::uint32_t hash = 0;
        std::int32_t value = 0;
    };
    std::string name;
    std::uint32_t hash = 0;
    std::vector<Item> values;
};

// The template database `world`, editable. `mod_components`: the mod's own component types (the
// `component` assets, component_defs) are part of it, as COMP chunks after the stock ones (no rows
// yet) and flgt entries appended, in that order, unless the data already holds them
// (docs/mod_assets.md "VR components"); none: the data as it is (the stock round-trip check).
class World {
public:
    World(const Bytes &data, const std::vector<ComponentDef> &mod_components);
    std::vector<Chunk> roots;
    std::vector<Comp> comps;                        // file order
    std::map<std::string, int> bits;                // flgt: component type -> flag bit
    std::vector<std::string> bits_order;            // flgt order
    std::map<std::uint32_t, Bytes> flgs;            // template id -> 32-byte component set
    std::vector<std::uint32_t> flgs_order;
    std::vector<std::uint32_t> uniq;
    std::map<std::string, std::vector<std::uint32_t>> names;   // Name -> template ids
    std::set<std::string> multi;                    // multi-row components
    std::vector<EnumType> enums;                    // the `enum` chunk, file order
    bool flgs_dirty = false, uniq_dirty = false;

    const Comp *comp(const std::string &name) const;
    Comp *comp(const std::string &name);
    std::uint32_t template_id(const std::string &name) const;   // InheritError unless exactly one
    const EnumType *enum_type(std::string_view name) const;
    // The enum type a component's field holds (by field name hash; tdb_enums.cpp: from the code's
    // readers), null if it isn't a known enum field.
    const EnumType *field_enum(const std::string &comp, std::uint32_t field) const;
    bool has_flag(std::uint32_t tid, const std::string &comp) const;
    void set_flag(std::uint32_t tid, const std::string &comp, bool on);
    void add_template(std::uint32_t tid);
    Bytes serialize();

private:
    Chunk &root(const std::string &tag);
    void add_mod_components(const std::vector<ComponentDef> &defs);
};

// The stock `world` TDB's bytes from <game_data>/vz.wad.
Bytes stock_world(const fs::path &game_data);

// Template keys: component -> (row ->) field.
class TemplateSchema : public Schema {
public:
    explicit TemplateSchema(const World &world, std::map<std::uint32_t, std::string> field_names = {})
        : w_(world), field_names_(std::move(field_names)) {}
    std::string kind() const override { return "template"; }
    std::vector<std::string> meta() const override { return {"id"}; }
    bool from_scratch() const override { return true; }
    std::pair<Key, std::string> canon(const Path &path, const std::string &key, const Value *value) const override;
    std::optional<std::string> removable(const Path &path) const override;
    bool rows(const Path &path) const override;
    Table stock(const std::string &name, const Asset &asset) const override;
    std::optional<std::string> describe(const std::vector<std::string> &header, const Table &table) const override;
    const World &world() const { return w_; }

private:
    std::pair<Key, std::string> field(const std::string &comp, const std::string &key, const Value *value) const;
    Table row_table(const Comp &c, const std::optional<Bytes> &row, const SourceRef &src) const;
    const World &w_;
    std::map<std::uint32_t, std::string> field_names_;
};

// A template reference as authored (a link row's `child`): 8 hex digits (the id) or a template's
// Name (our new template (derived or from scratch) of that name, else the one stock template of it) -> the template id;
// ValueError for a Name no template (or several) has.
std::uint32_t template_ref(const World &stock, const Assets &assets, const std::string &text);
using TemplateRef = std::function<std::uint32_t(const std::string &)>;
// [row bytes] of a resolved component table (null: the template doesn't have it).
std::vector<Bytes> encode_rows(const Comp &c, const Table *ct, bool multi, const std::string *new_name,
                               const TemplateRef &template_ref);

// What build_world did per template asset.
struct TemplateReport {
    const Asset *asset;
    std::uint32_t id;
    std::vector<std::string> comps;   // components rewritten
    int flags;                        // flag bits changed
};

// The stock world with every template asset written (overrides first, then new ones, each in
// file order); only components whose resolved rows differ are rewritten.
Bytes build_world(const Bytes &stock, const std::vector<const Asset *> &templates, const Assets &assets,
                  std::vector<TemplateReport> *report = nullptr,
                  const std::map<std::uint32_t, std::string> &field_names = {});

}  // namespace mc2vr::assets
