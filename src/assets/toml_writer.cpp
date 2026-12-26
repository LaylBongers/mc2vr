#include "assets/toml_writer.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>

#include "assets/common.hpp"

namespace mc2vr::assets {

namespace {

bool bare_key(const std::string &k)
{
    if (k.empty())
        return false;
    for (unsigned char c : k)
        if (!(std::isalnum(c) || c == '_' || c == '-'))
            return false;
    return true;
}

bool is_row_array(const Value &v)
{
    if (!v.is_array() || v.arr.empty())
        return false;
    return std::all_of(v.arr.begin(), v.arr.end(), [](const Value &x) { return x.is_table(); });
}

// A sub-table written as one dotted line in its parent's section (`"DefaultLib.hair".flags = […]`):
// exactly one entry, a plain value.
bool dotted_table(const Value &v)
{
    return v.is_table() && v.table.size() == 1 && !v.table[0].second.is_table() && !is_row_array(v.table[0].second);
}

std::string inline_value(const Value &v);

std::string inline_table(const Value &t)
{
    Value s = sorted(t);
    if (s.table.empty())
        return "{}";
    std::string out = "{ ";
    for (std::size_t i = 0; i < s.table.size(); i++)
        out += (i ? ", " : "") + toml_key(s.table[i].first) + " = " + inline_value(s.table[i].second);
    return out + " }";
}

std::string inline_value(const Value &v)
{
    switch (v.kind) {
    case Value::Kind::None: throw ValueError("TOML has no null value");
    case Value::Kind::Bool: return v.b ? "true" : "false";
    case Value::Kind::Int: return std::to_string(v.i);
    case Value::Kind::Float: return toml_float(v.f);
    case Value::Kind::String: return toml_string(v.s);
    case Value::Kind::Array: {
        std::string out = "[";
        for (std::size_t i = 0; i < v.arr.size(); i++)
            out += (i ? ", " : "") + inline_value(v.arr[i]);
        return out + "]";
    }
    case Value::Kind::Table: return inline_table(v);
    }
    return {};
}

std::string header_path(const std::vector<std::string> &path)
{
    std::string out;
    for (std::size_t i = 0; i < path.size(); i++)
        out += (i ? "." : "") + toml_key(path[i]);
    return out;
}

// Entries of a table in canonical order: sorted by key; at the top level `kind` first.
std::vector<const std::pair<std::string, Value> *> ordered(const Value &t, bool root)
{
    std::vector<const std::pair<std::string, Value> *> out;
    for (const auto &e : t.table)
        out.push_back(&e);
    std::sort(out.begin(), out.end(), [root](const auto *a, const auto *b) {
        if (root && (a->first == "kind") != (b->first == "kind"))
            return a->first == "kind";
        return a->first < b->first;
    });
    return out;
}

// One section's body (its key = value lines), then its sub-sections.
void section(std::string &out, const Value &t, const std::vector<std::string> &path)
{
    bool root = path.empty();
    auto items = ordered(t, root);
    for (const auto *e : items) {
        const Value &v = e->second;
        if (v.is_table() && !root && dotted_table(v))
            out += toml_key(e->first) + "." + toml_key(v.table[0].first) + " = " + inline_value(v.table[0].second) + "\n";
        else if (!v.is_table() && !is_row_array(v))
            out += toml_key(e->first) + " = " + inline_value(v) + "\n";
    }
    for (const auto *e : items) {
        const Value &v = e->second;
        std::vector<std::string> sub = path;
        sub.push_back(e->first);
        if (v.is_table() && !(!root && dotted_table(v))) {
            // a header only where it carries something: lines of its own, or an empty table (data)
            bool own = v.table.empty();
            for (const auto &[k, x] : v.table)
                own = own || (!x.is_table() && !is_row_array(x)) || dotted_table(x);
            if (own) {
                if (!out.empty())
                    out += "\n";
                out += "[" + header_path(sub) + "]\n";
            }
            section(out, v, sub);
        } else if (is_row_array(v)) {
            for (const Value &row : v.arr) {
                if (!out.empty())
                    out += "\n";
                out += "[[" + header_path(sub) + "]]\n";
                section(out, row, sub);
            }
        }
    }
}

}  // namespace

std::string toml_inline(const Value &v)
{
    return inline_value(v);
}

std::string toml_float(double x)
{
    if (std::isnan(x))
        return std::signbit(x) ? "-nan" : "nan";
    if (std::isinf(x))
        return x < 0 ? "-inf" : "inf";
    char b[64];
    auto r = std::to_chars(b, b + sizeof b, x);
    std::string s(b, r.ptr);
    if (s.find_first_of(".e") == std::string::npos)
        s += ".0";
    return s;
}

std::string value_text(const Value &v)
{
    return v.is_none() ? "(none)" : toml_inline(v);
}

std::string toml_key(const std::string &k)
{
    return bare_key(k) ? k : toml_string(k);
}

std::string toml_string(const std::string &s)
{
    bool has_backslash = s.find('\\') != std::string::npos;
    bool literal_ok = s.find('\'') == std::string::npos;
    for (unsigned char c : s)
        if (c < 0x20 || c == 0x7f)
            literal_ok = false;
    if (has_backslash && literal_ok)
        return "'" + s + "'";
    std::string out = "\"";
    for (unsigned char c : s) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\t': out += "\\t"; break;
        case '\n': out += "\\n"; break;
        case '\f': out += "\\f"; break;
        case '\r': out += "\\r"; break;
        default:
            if (c < 0x20 || c == 0x7f) {
                char u[8];
                std::snprintf(u, sizeof u, "\\u%04X", c);
                out += u;
            } else {
                out += char(c);
            }
        }
    }
    return out + "\"";
}

std::string write_toml(const Value &root)
{
    if (!root.is_table())
        throw ValueError("an asset file is a table");
    std::string out;
    section(out, root, {});
    return out;
}

Value sorted(const Value &v)
{
    Value out = v;
    if (v.is_table()) {
        for (auto &[k, x] : out.table)
            x = sorted(x);
        std::sort(out.table.begin(), out.table.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    } else if (v.is_array()) {
        for (Value &x : out.arr)
            x = sorted(x);
    }
    return out;
}

bool identical(const Value &a, const Value &b)
{
    if (a.kind != b.kind)
        return false;
    switch (a.kind) {
    case Value::Kind::None: return true;
    case Value::Kind::Bool: return a.b == b.b;
    case Value::Kind::Int: return a.i == b.i;
    case Value::Kind::Float:
        // bit-identical (-0.0 vs 0.0, NaN payload aside)
        return (std::isnan(a.f) && std::isnan(b.f)) || (a.f == b.f && std::signbit(a.f) == std::signbit(b.f));
    case Value::Kind::String: return a.s == b.s;
    case Value::Kind::Array:
        if (a.arr.size() != b.arr.size())
            return false;
        for (std::size_t i = 0; i < a.arr.size(); i++)
            if (!identical(a.arr[i], b.arr[i]))
                return false;
        return true;
    case Value::Kind::Table:
        if (a.table.size() != b.table.size())
            return false;
        for (std::size_t i = 0; i < a.table.size(); i++)
            if (a.table[i].first != b.table[i].first || !identical(a.table[i].second, b.table[i].second))
                return false;
        return true;
    }
    return false;
}

}  // namespace mc2vr::assets
