// Authored values: what an asset file (TOML) holds, as the reference's assets.load gives it (a dict
// with its keys sorted, lists, str, int, float, bool). Key order in a file carries no meaning;
// ordered data is an array (docs/mod_assets.md "Inheritance").
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace mc2vr::assets {

struct Value {
    enum class Kind { None, Bool, Int, Float, String, Array, Table };
    using Entries = std::vector<std::pair<std::string, Value>>;

    Kind kind = Kind::None;
    bool b = false;
    std::int64_t i = 0;
    double f = 0.0;
    std::string s;
    std::vector<Value> arr;
    Entries table;

    Value() = default;
    static Value boolean(bool v) { Value x; x.kind = Kind::Bool; x.b = v; return x; }
    static Value integer(std::int64_t v) { Value x; x.kind = Kind::Int; x.i = v; return x; }
    static Value real(double v) { Value x; x.kind = Kind::Float; x.f = v; return x; }
    static Value string(std::string v) { Value x; x.kind = Kind::String; x.s = std::move(v); return x; }
    static Value array(std::vector<Value> v = {}) { Value x; x.kind = Kind::Array; x.arr = std::move(v); return x; }
    static Value make_table(Entries v = {}) { Value x; x.kind = Kind::Table; x.table = std::move(v); return x; }

    bool is_none() const { return kind == Kind::None; }
    bool is_bool() const { return kind == Kind::Bool; }
    bool is_int() const { return kind == Kind::Int; }          // Python int, not bool
    bool is_float() const { return kind == Kind::Float; }
    bool is_number() const { return kind == Kind::Int || kind == Kind::Float; }   // int/float, not bool
    bool is_string() const { return kind == Kind::String; }
    bool is_array() const { return kind == Kind::Array; }
    bool is_table() const { return kind == Kind::Table; }
    // Python's float(v) for int / float / bool.
    double number() const { return kind == Kind::Float ? f : kind == Kind::Int ? double(i) : b ? 1.0 : 0.0; }

    // Table access (nullptr if absent / not a table).
    const Value *get(std::string_view key) const;
    Value *get(std::string_view key);
    bool has(std::string_view key) const { return get(key) != nullptr; }
    // Sets (keeps the position of an existing key, as a dict).
    void set(const std::string &key, Value v);

    bool operator==(const Value &o) const;
};

// Python's str(v) / fmt_value-style rendering for messages: 'x', 1, 1.0, ['a', 1].
std::string py_repr(const Value &v);

}  // namespace mc2vr::assets
