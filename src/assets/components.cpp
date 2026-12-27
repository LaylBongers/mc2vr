#include "assets/components.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "assets/toml_writer.hpp"

namespace mc2vr::assets {

namespace {

const std::pair<const char *, ComponentDef::Type> TYPES[] = {
    {"int", ComponentDef::Type::Int},   {"bool", ComponentDef::Type::Bool},   {"enum", ComponentDef::Type::Enum},
    {"hash", ComponentDef::Type::Hash}, {"float", ComponentDef::Type::Float},
};

std::string keys_of(const Value &t, std::initializer_list<const char *> known, const std::string &at)
{
    std::string extra;
    for (const auto &[k, v] : t.table)
        if (std::find_if(known.begin(), known.end(), [&](const char *x) { return k == x; }) == known.end())
            extra += (extra.empty() ? "" : ", ") + k;
    if (!extra.empty()) {
        std::string all;
        for (const char *x : known)
            all += (all.empty() ? "" : ", ") + std::string(x);
        throw AssetError(at + ": unknown key(s) " + extra + " (known: " + all + ")");
    }
    return {};
}

const std::string *string_at(const Value &t, const char *key, const std::string &at, bool required)
{
    const Value *v = t.get(key);
    if (!v) {
        if (required)
            throw AssetError(at + ": `" + key + "` missing");
        return nullptr;
    }
    if (!v->is_string())
        throw AssetError(at + ": `" + key + "`: a string");
    return &v->s;
}

}  // namespace

const char *type_name(ComponentDef::Type t)
{
    for (const auto &[n, x] : TYPES)
        if (x == t)
            return n;
    return "?";
}

std::uint32_t ComponentDef::Field::schm_type() const
{
    switch (type) {
    case Type::Hash: return 6;
    case Type::Float: return 7;
    default: return 5;
    }
}

std::uint32_t ComponentDef::Field::default_bits() const
{
    const Value &v = default_value;
    switch (type) {
    case Type::Float: {
        float x = float(v.number());
        std::uint32_t u;
        std::memcpy(&u, &x, 4);
        return u;
    }
    case Type::Hash: return v.is_string() ? hash_of(v.s) : std::uint32_t(v.i);
    case Type::Enum: return v.is_string() ? std::uint32_t(value(v.s)) : std::uint32_t(std::int32_t(v.i));
    case Type::Bool: return v.is_bool() ? std::uint32_t(v.b) : std::uint32_t(v.i);
    default: return std::uint32_t(std::int32_t(v.i));
    }
}

std::int32_t ComponentDef::Field::value(std::string_view n) const
{
    for (const auto &[k, x] : values)
        if (k == n)
            return x;
    throw AssetError(name + ": no enum value " + std::string(n));
}

const ComponentDef::Field *ComponentDef::field(std::string_view n) const
{
    for (const Field &f : fields)
        if (f.name == n)
            return &f;
    return nullptr;
}

const ComponentDef::Field *ComponentDef::field_by_hash(std::uint32_t h) const
{
    for (const Field &f : fields)
        if (name_hash(f.name) == h)
            return &f;
    return nullptr;
}

const ComponentDef::Field &ComponentDef::require(std::string_view n) const
{
    if (const Field *f = field(n))
        return *f;
    throw AssetError(file + ": " + name + " has no field " + std::string(n));
}

Value ComponentDef::check(const Field &f, const Value &v) const
{
    const std::string at = name + "." + f.name + " = " + value_text(v);
    switch (f.type) {
    case Type::Bool:
        if (v.is_bool())
            return Value::integer(v.b);
        if (v.is_int() && (v.i == 0 || v.i == 1))
            return v;
        throw ValueError(at + ": a bool (true / false, 1 / 0)");
    case Type::Enum: {
        std::string names;
        for (const auto &[k, x] : f.values) {
            if ((v.is_string() && v.s == k) || (v.is_int() && v.i == x))
                return Value::integer(x);
            names += (names.empty() ? "" : ", ") + k + " = " + std::to_string(x);
        }
        throw ValueError(at + ": one of " + names);
    }
    case Type::Int:
        if (v.is_int() && v.i >= INT32_MIN && v.i <= INT32_MAX)
            return v;
        throw ValueError(at + ": a 32-bit integer");
    case Type::Float:
        if (v.is_number())
            return v;
        throw ValueError(at + ": a number");
    case Type::Hash:
        if (v.is_string() || (v.is_int() && v.i >= 0 && v.i <= INT64_C(0xFFFFFFFF)))
            return v;
        throw ValueError(at + ": a name or 8 hex digits");
    }
    return v;
}

ComponentDef component_def(const Asset &a)
{
    ComponentDef d;
    d.name = a.name;
    d.file = a.file;
    keys_of(a.data, {"kind", "doc", "fields"}, a.file);
    if (const std::string *s = string_at(a.data, "doc", a.file, false))
        d.doc = *s;
    const Value *fs = a.get("fields");
    if (!fs || !fs->is_array() || fs->arr.empty())
        throw AssetError(a.file + ": `fields`: an array of tables ([[fields]]), in row order");
    for (std::size_t k = 0; k < fs->arr.size(); k++) {
        const Value &t = fs->arr[k];
        const std::string at = a.file + " fields[" + std::to_string(k) + "]";
        if (!t.is_table())
            throw AssetError(at + ": a table");
        keys_of(t, {"name", "type", "default", "values", "doc"}, at);
        ComponentDef::Field f;
        f.name = *string_at(t, "name", at, true);
        if (d.field(f.name) || d.field_by_hash(name_hash(f.name)))
            throw AssetError(at + ": the field " + f.name + " is defined twice");
        const std::string &ty = *string_at(t, "type", at, true);
        bool known = false;
        for (const auto &[n, x] : TYPES)
            if (ty == n) {
                f.type = x;
                known = true;
            }
        if (!known)
            throw AssetError(at + ": type " + ty + ": one of int, bool, enum, hash, float");
        if (const std::string *s = string_at(t, "doc", at, false))
            f.doc = *s;
        const Value *vals = t.get("values");
        if ((vals != nullptr) != (f.type == ComponentDef::Type::Enum))
            throw AssetError(at + ": `values` (a table name = value) is an enum's, and an enum's only");
        if (vals) {
            if (!vals->is_table() || vals->table.empty())
                throw AssetError(at + ": `values`: a table name = value");
            for (const auto &[n, x] : vals->table) {
                if (!x.is_int() || x.i < INT32_MIN || x.i > INT32_MAX)
                    throw AssetError(at + ": values." + n + ": a 32-bit integer");
                f.values.emplace_back(n, std::int32_t(x.i));
            }
            std::stable_sort(f.values.begin(), f.values.end(),
                             [](const auto &x, const auto &y) { return x.second < y.second; });
        }
        const Value *def = t.get("default");
        if (!def)
            throw AssetError(at + ": `default` missing (what a row without the field holds)");
        f.default_value = *def;
        try {
            d.check(f, *def);
        } catch (const ValueError &e) {
            throw AssetError(at + ": default: " + e.what());
        }
        d.fields.push_back(std::move(f));
    }
    return d;
}

std::vector<ComponentDef> component_defs(const Assets &assets)
{
    std::vector<ComponentDef> out;
    for (const Asset &a : assets.assets())
        if (a.kind() == "component")
            out.push_back(component_def(a));
    std::sort(out.begin(), out.end(), [](const ComponentDef &x, const ComponentDef &y) { return x.name < y.name; });
    return out;
}

const ComponentDef *find_def(const std::vector<ComponentDef> &defs, std::string_view name)
{
    for (const ComponentDef &d : defs)
        if (d.name == name)
            return &d;
    return nullptr;
}

}  // namespace mc2vr::assets
