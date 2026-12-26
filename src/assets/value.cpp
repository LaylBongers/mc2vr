#include "assets/value.hpp"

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
    // Numbers compare by value across int / float / bool (1 == 1.0 == true): a bit field authored
    // as a boolean reads back from the stock row as an integer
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

}  // namespace mc2vr::assets
