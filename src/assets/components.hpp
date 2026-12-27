// The `component` kind (docs/mod_assets.md "component"): the definitions of the mod's own template
// components, one asset each (assets/components/<Name>.toml): its fields in row order, each with a
// type, a default and (an enum) its values. The World writes our COMP chunks and flgt entries from
// them, templates are checked against them, the generators and the editor read them. The carrier
// keeps its own readers and defaults (docs/code_structure.md); the data's schm is the only thing
// the two sides share.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "assets/assets.hpp"

namespace mc2vr::assets {

struct ComponentDef {
    // A field's type as authored; each is a 4-byte schm field: int / bool / enum schm type 5
    // (signed 32-bit), hash 6 (a name hash: a name or 8 hex digits), float 7.
    enum class Type { Int, Bool, Enum, Hash, Float };
    struct Field {
        std::string name;
        Type type = Type::Int;
        Value default_value;                                     // as a template authors it
        std::vector<std::pair<std::string, std::int32_t>> values;   // an enum's {name, value}, in file order
        std::string doc;

        std::uint32_t schm_type() const;
        // The 4 row bytes the default stands for (a float's bits, a hash's name hash).
        std::uint32_t default_bits() const;
        // An enum value by name (AssetError if none).
        std::int32_t value(std::string_view name) const;
    };
    std::string name;
    std::string file;   // the definition's asset file
    std::string doc;
    std::vector<Field> fields;   // row order: field k at byte 4k

    const Field *field(std::string_view name) const;
    const Field *field_by_hash(std::uint32_t hash) const;
    // The field of that name, AssetError if the definition lacks it (a generator's field).
    const Field &require(std::string_view name) const;
    std::uint32_t row_size() const { return std::uint32_t(4 * fields.size()); }
    // The authored value `v` checked against field `f` (an enum's value or name, a bool's 0 / 1 /
    // true / false) and normalised to what Comp::put writes (an enum name -> its value); ValueError.
    Value check(const Field &f, const Value &v) const;
};

// A `component` asset's definition (AssetError on a malformed one).
ComponentDef component_def(const Asset &a);
// Every component definition of the asset set, in name order (the order the world lists them).
std::vector<ComponentDef> component_defs(const Assets &assets);
const ComponentDef *find_def(const std::vector<ComponentDef> &defs, std::string_view name);
const char *type_name(ComponentDef::Type t);

}  // namespace mc2vr::assets
