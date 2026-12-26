#include "assets/inherit.hpp"

#include <algorithm>

#include "assets/assets.hpp"
#include "assets/pynum.hpp"

namespace mc2vr::assets {

// ---- Entry / Table ---------------------------------------------------------------------------

Entry::Entry(const Entry &o) : key(o.key), name(o.name), value(o.value), source(o.source)
{
    if (o.table)
        table = std::make_unique<Table>(*o.table);
}

Entry &Entry::operator=(const Entry &o)
{
    if (this != &o) {
        Entry tmp(o);
        *this = std::move(tmp);
    }
    return *this;
}

const Entry *Table::find(const Key &k) const
{
    for (const Entry &e : items)
        if (e.key == k)
            return &e;
    return nullptr;
}

Entry *Table::find(const Key &k)
{
    return const_cast<Entry *>(static_cast<const Table *>(this)->find(k));
}

const Table *Table::table(const Key &k) const
{
    const Entry *e = find(k);
    return e && e->table ? e->table.get() : nullptr;
}

void Table::set_leaf(const Key &k, std::string nm, Value v, SourceRef src)
{
    Entry *e = find(k);
    if (!e) {
        items.emplace_back();
        e = &items.back();
        e->key = k;
    }
    e->name = std::move(nm);
    e->value = std::move(v);
    e->source = std::move(src);
    e->table.reset();
}

Table &Table::set_table(const Key &k, std::string nm, Table t)
{
    Entry *e = find(k);
    if (!e) {
        items.emplace_back();
        e = &items.back();
        e->key = k;
    }
    e->name = std::move(nm);
    e->value = Value();
    e->source.reset();
    e->table = std::make_unique<Table>(std::move(t));
    return *e->table;
}

void Table::erase(const Key &k)
{
    items.erase(std::remove_if(items.begin(), items.end(), [&](const Entry &e) { return e.key == k; }), items.end());
}

std::string Table::name(const Key &k) const
{
    const Entry *e = find(k);
    return e ? e->name : k.text();
}

// ---- formatting ------------------------------------------------------------------------------

std::string fmt_path(const Path &path, const std::string *last)
{
    std::string out;
    for (const Key &k : path)
        out += (out.empty() ? "" : ".") + k.text();
    if (last)
        out += (path.empty() ? "" : ".") + *last;
    return out;
}

std::string fmt_key(const std::string &k)
{
    bool bare = !k.empty();
    for (unsigned char c : k)
        if (!(std::isalnum(c) || c == '_' || c == '-' || c >= 0x80))
            bare = false;
    if (bare)
        return k;
    std::string out = "\"";
    for (char c : k) {
        if (c == '\\' || c == '"')
            out.push_back('\\');
        out.push_back(c);
    }
    return out + "\"";
}

std::string fmt_value(const Value &v)
{
    switch (v.kind) {
    case Value::Kind::Bool: return v.b ? "true" : "false";
    case Value::Kind::String: {
        std::string out = "\"";
        for (char c : v.s) {
            if (c == '\\' || c == '"')
                out.push_back('\\');
            out.push_back(c);
        }
        return out + "\"";
    }
    case Value::Kind::Float: return py::repr(v.f);
    case Value::Kind::Array: {
        std::string out = "[";
        for (std::size_t i = 0; i < v.arr.size(); i++)
            out += (i ? ", " : "") + fmt_value(v.arr[i]);
        return out + "]";
    }
    case Value::Kind::Int: return std::to_string(v.i);
    default: return py_repr(v);
    }
}

namespace {

std::string ljust(std::string s, std::size_t n)
{
    if (s.size() < n)
        s.append(n - s.size(), ' ');
    return s;
}

bool is_hex_name(const std::string &s) { return is_hex8(s); }

std::string join(const std::vector<std::string> &v, const std::string &sep)
{
    std::string out;
    for (std::size_t i = 0; i < v.size(); i++)
        out += (i ? sep : "") + v[i];
    return out;
}

}  // namespace

std::string dump(const Table &t, const Schema *describe, const std::vector<std::string> &header)
{
    auto label = [](const SourceRef &s) { return s ? s->label : std::string("None"); };
    std::vector<std::string> lines;
    for (const Entry &e : t.items) {
        if (!e.is_table())
            lines.push_back(ljust(fmt_key(e.name) + " = " + fmt_value(e.value), 44) + "  # " + label(e.source));
        else if (e.table->rows && e.table->items.empty())
            lines.push_back(ljust(fmt_key(e.name) + " = []", 44) + "  # " + label(e.table->source));
    }
    for (const Entry &e : t.items) {
        if (!e.is_table() || (e.table->rows && e.table->items.empty()))
            continue;
        std::vector<std::string> h = header;
        h.push_back(fmt_key(e.name));
        std::vector<const Table *> subs;
        if (e.table->rows)
            for (const Entry &r : e.table->items)
                subs.push_back(r.table.get());
        else
            subs.push_back(e.table.get());
        for (const Table *sub_t : subs) {
            if (!lines.empty())
                lines.push_back("");
            std::string hdr = e.table->rows ? "[[" + join(h, ".") + "]]" : "[" + join(h, ".") + "]";
            lines.push_back(ljust(hdr, 44) + "  # " + label(sub_t->source));
            if (describe)
                if (auto extra = describe->describe(h, *sub_t))
                    lines.push_back("# " + *extra);
            std::string sub = dump(*sub_t, describe, h);
            if (!sub.empty())
                lines.push_back(sub);
        }
    }
    return join(lines, "\n");
}

// ---- layers ----------------------------------------------------------------------------------

Table layer(const Value &d, const SourceRef &source, const Schema &schema, const Path &path,
            const std::vector<std::string> &shown)
{
    Table t(source);
    for (const auto &[k, v] : d.table) {
        std::pair<Key, std::string> c;
        try {
            c = schema.canon(path, k, &v);
        } catch (const InheritError &err) {
            if (path.size() < 2)
                throw;
            throw InheritError("[" + join(shown, ".") + "] " + err.what());
        }
        auto &[ck, disp] = c;
        if (const Entry *e = t.find(ck))
            throw InheritError("[" + fmt_path(path, &disp) + "]: given twice (as " + py::repr(std::string_view(e->name)) +
                               " and " + py::repr(std::string_view(k)) + ")");
        Path p2 = path;
        p2.push_back(ck);
        if (schema.rows(p2)) {   // an array of rows (canon checked: a list of tables)
            Table rt(source, std::nullopt, true);
            for (std::size_t i = 0; i < v.arr.size(); i++) {
                Path p3 = p2;
                p3.push_back(Key::of(std::to_string(i)));
                std::vector<std::string> s3 = shown;
                s3.push_back(fmt_key(k) + "[" + std::to_string(i) + "]");
                rt.set_table(Key::of(std::to_string(i)), std::to_string(i), layer(v.arr[i], source, schema, p3, s3));
            }
            t.set_table(ck, disp, std::move(rt));
        } else if (v.is_table()) {
            std::vector<std::string> s2 = shown;
            s2.push_back(fmt_key(k));
            t.set_table(ck, disp, layer(v, source, schema, p2, s2));
        } else {
            t.set_leaf(ck, disp, v, source);
        }
    }
    return t;
}

void merge(Table &dst, const Table &src)
{
    for (const Entry &v : src.items) {
        Entry *cur = dst.find(v.key);
        if (v.is_table() && cur && cur->is_table() && !v.table->rows) {
            merge(*cur->table, *v.table);
            if (!is_hex_name(v.name))   // display the key as an author wrote it (not a bare hash)
                cur->name = v.name;
        } else if (v.is_table()) {
            dst.set_table(v.key, v.name, *v.table);
        } else {
            dst.set_leaf(v.key, v.name, v.value, v.source);
        }
    }
}

std::vector<std::string> parse_path(const std::string &s)
{
    std::vector<std::string> out;
    std::size_t i = 0;
    auto strip = [](std::string x) {
        const char *ws = " \t\n\r\f\v";
        std::size_t a = x.find_first_not_of(ws);
        if (a == std::string::npos)
            return std::string();
        std::size_t b = x.find_last_not_of(ws);
        return x.substr(a, b - a + 1);
    };
    while (true) {
        if (i < s.size() && (s[i] == '"' || s[i] == '\'')) {
            char q = s[i];
            std::size_t e = s.find(q, i + 1);
            if (e == std::string::npos)
                throw InheritError("remove " + py::repr(std::string_view(s)) + ": unterminated quote");
            out.push_back(s.substr(i + 1, e - i - 1));
            i = e + 1;
        } else {
            std::size_t e = s.find('.', i);
            if (e == std::string::npos)
                e = s.size();
            std::string seg = strip(s.substr(i, e - i));
            if (seg.empty())
                throw InheritError("remove " + py::repr(std::string_view(s)) + ": empty key");
            out.push_back(seg);
            i = e;
        }
        if (i == s.size())
            return out;
        if (s[i] != '.')
            throw InheritError("remove " + py::repr(std::string_view(s)) + ": expected '.' at " + std::to_string(i));
        i++;
    }
}

void remove(Table &dst, const std::string &entry, const Schema &schema)
{
    std::vector<std::string> segs = parse_path(entry);
    Table *t = &dst;
    Path path;
    for (std::size_t n = 0; n < segs.size(); n++) {
        bool last = n == segs.size() - 1;
        auto [ck, disp] = schema.canon(path, segs[n], nullptr);   // a path, no value to check
        Entry *e = t ? t->find(ck) : nullptr;
        if (!e)
            throw InheritError("remove " + py::repr(std::string_view(entry)) + ": nothing inherited at " + fmt_path(path, &disp));
        if (last) {
            Path p2 = path;
            p2.push_back(ck);
            if (auto why = schema.removable(p2))
                throw InheritError("remove " + py::repr(std::string_view(entry)) + ": " + *why);
            t->erase(ck);
        } else {
            t = e->table.get();   // a leaf: the next segment finds nothing
            path.push_back(ck);
        }
    }
}

Value content(const Asset &a, const Schema *schema)
{
    static const char *META[] = {"kind", "inherits", "include", "remove"};
    std::vector<std::string> skip(std::begin(META), std::end(META));
    if (schema)
        for (const std::string &m : schema->meta())
            skip.push_back(m);
    Value out = Value::make_table();
    for (const auto &[k, v] : a.data.table)
        if (std::find(skip.begin(), skip.end(), k) == skip.end())
            out.table.emplace_back(k, v);
    return out;
}

Table resolve(const Asset &a, const Schema &schema, const Assets &assets, std::vector<std::string> stack)
{
    const std::string &at = a.file;
    if (std::find(stack.begin(), stack.end(), a.name) != stack.end())
        throw InheritError(at + ": inherits itself through " + join(stack, " -> "));
    const Value *parent = a.data.get("inherits");
    if (!parent || !parent->is_string() || parent->s.empty())
        throw InheritError(at + ": `inherits` missing: the stock " + schema.kind() +
                           " it overrides (its own name) or derives from");
    const Asset *ours = parent->s != a.name ? assets.find(parent->s, schema.kind()) : nullptr;
    Table t;
    try {
        if (ours) {
            stack.push_back(a.name);
            t = resolve(*ours, schema, assets, stack);
        } else {
            t = schema.stock(parent->s, a);
        }
    } catch (const InheritError &err) {
        throw InheritError(at + ": inherits " + parent->s + ": " + err.what());
    }
    const Value *inc = a.data.get("include");
    Value none_list = Value::array();
    if (!inc)
        inc = &none_list;
    bool ok = inc->is_array();
    if (ok)
        for (const Value &x : inc->arr)
            ok = ok && x.is_string();
    if (!ok)
        throw InheritError(at + ": `include`: a list of fragment paths (\"rigs/player_gear\")");
    for (const Value &p : inc->arr) {
        const Asset &f = assets.fragment(p.s, schema.kind(), at);
        try {
            merge(t, layer(content(f, &schema), make_source(f.file), schema));
        } catch (const InheritError &err) {
            throw InheritError(f.file + " (included by " + at + "): " + err.what());
        }
    }
    const Value *rm = a.data.get("remove");
    if (!rm)
        rm = &none_list;
    ok = rm->is_array();
    if (ok)
        for (const Value &x : rm->arr)
            ok = ok && x.is_string();
    if (!ok)
        throw InheritError(at + ": `remove`: a list of key paths (\"Stimulus\")");
    try {
        for (const Value &e : rm->arr)
            remove(t, e.s, schema);
        merge(t, layer(content(a, &schema), make_source(at), schema));
    } catch (const InheritError &err) {
        throw InheritError(at + ": " + err.what());
    }
    return t;
}

}  // namespace mc2vr::assets
