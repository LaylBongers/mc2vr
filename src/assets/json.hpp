// A minimal JSON reader for the glTF header (gltf.cpp): objects, arrays, strings, numbers (an
// integer literal as an int, one with a fraction or exponent as a float), true / false / null.
#pragma once

#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace mc2vr::assets::json {

struct Value {
    enum class Kind { Null, Bool, Int, Float, String, Array, Object };
    Kind kind = Kind::Null;
    bool b = false;
    long long i = 0;
    double f = 0.0;
    std::string s;
    std::vector<Value> arr;
    std::vector<std::pair<std::string, Value>> obj;

    const Value *get(std::string_view key) const;
    bool has(std::string_view key) const { return get(key) != nullptr; }
    const Value &operator[](std::string_view key) const;   // throws if absent
    const Value &operator[](std::size_t i) const;           // throws if out of range
    bool is_number() const { return kind == Kind::Int || kind == Kind::Float; }
    double number() const;                                   // int / float / bool as double
    long long integer() const;                               // an int (throws otherwise)
    const std::string &str() const;
};

Value parse(std::string_view text);

}  // namespace mc2vr::assets::json
