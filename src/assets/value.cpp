#include "assets/value.hpp"

#include "assets/pynum.hpp"

namespace mc2vr::assets {

const Value *Value::get(std::string_view key) const
{
    if (kind != Kind::Table)
        return nullptr;
    for (const auto &[k, v] : table)
        if (k == key)
            return &v;
    return nullptr;
}

Value *Value::get(std::string_view key)
{
    return const_cast<Value *>(static_cast<const Value *>(this)->get(key));
}

void Value::set(const std::string &key, Value v)
{
    if (Value *cur = get(key))
        *cur = std::move(v);
    else
        table.emplace_back(key, std::move(v));
}

bool Value::operator==(const Value &o) const
{
    // Python equality: 1 == 1.0 == True
    if ((is_number() || is_bool()) && (o.is_number() || o.is_bool())) {
        if (is_int() && o.is_int())
            return i == o.i;
        return number() == o.number();
    }
    if (kind != o.kind)
        return false;
    switch (kind) {
    case Kind::None: return true;
    case Kind::String: return s == o.s;
    case Kind::Array: return arr == o.arr;
    case Kind::Table: return table == o.table;
    default: return false;
    }
}

std::string py_repr(const Value &v)
{
    switch (v.kind) {
    case Value::Kind::None: return "None";
    case Value::Kind::Bool: return v.b ? "True" : "False";
    case Value::Kind::Int: return std::to_string(v.i);
    case Value::Kind::Float: return py::repr(v.f);
    case Value::Kind::String: return py::repr(std::string_view(v.s));
    case Value::Kind::Array: {
        std::string out = "[";
        for (std::size_t k = 0; k < v.arr.size(); k++)
            out += (k ? ", " : "") + py_repr(v.arr[k]);
        return out + "]";
    }
    case Value::Kind::Table: {
        std::string out = "{";
        for (std::size_t k = 0; k < v.table.size(); k++)
            out += (k ? ", " : "") + py::repr(std::string_view(v.table[k].first)) + ": " + py_repr(v.table[k].second);
        return out + "}";
    }
    }
    return "?";
}

}  // namespace mc2vr::assets
