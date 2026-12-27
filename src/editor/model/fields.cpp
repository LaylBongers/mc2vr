// Field types (docs/editor.md "Field types"): what each domain view value is, from the schema of
// its asset kind (the TDB schm and enum chunks for templates, the model schema for nodes and
// materials), and the TOML text of a new value of each type.
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>

#include "assets/model.hpp"
#include "assets/templates.hpp"
#include "assets/toml_writer.hpp"
#include "editor/model/browser.hpp"
#include "editor/model/project.hpp"

namespace mc2vr::editor {

using namespace assets;

const char *value_type_name(ValueType t)
{
    switch (t) {
    case ValueType::Text: return "text";
    case ValueType::Int: return "int";
    case ValueType::Float: return "float";
    case ValueType::Bool: return "bool";
    case ValueType::String: return "string";
    case ValueType::Reference: return "reference";
    case ValueType::References: return "references";
    case ValueType::Name: return "name";
    case ValueType::Choice: return "choice";
    case ValueType::Enum: return "enum";
    case ValueType::Flags: return "flags";
    case ValueType::Vector: return "vector";
    case ValueType::List: return "list";
    }
    return "text";
}

namespace {

bool ends_with(const std::string &s, const char *suffix)
{
    std::string x(suffix);
    return s.size() >= x.size() && s.compare(s.size() - x.size(), x.size(), x) == 0;
}

std::string trim(const std::string &s)
{
    std::size_t a = s.find_first_not_of(" \t\n"), b = s.find_last_not_of(" \t\n");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

FieldType int_type(double lo, double hi)
{
    FieldType t;
    t.type = ValueType::Int;
    t.min = lo;
    t.max = hi;
    return t;
}

FieldType simple(ValueType v)
{
    FieldType t;
    t.type = v;
    return t;
}

FieldType vector_type(std::vector<std::string> labels, int columns = 0, std::vector<std::string> rows = {})
{
    FieldType t;
    t.type = ValueType::Vector;
    t.labels = std::move(labels);
    t.columns = columns;
    t.rows = std::move(rows);
    return t;
}

using Target = FieldType::Target;
using Storage = FieldType::Storage;
using Nodes = FieldType::Nodes;

FieldType name_type(bool clearable)
{
    FieldType t;
    t.type = ValueType::Name;
    t.clearable = clearable;
    return t;
}

FieldType asset_ref(std::vector<std::string> kinds, Storage storage, bool clearable)
{
    FieldType t;
    t.type = ValueType::Reference;
    t.ref = Target::Asset;
    t.kinds = std::move(kinds);
    t.storage = storage;
    t.clearable = clearable;
    return t;
}

FieldType node_ref(std::string model, Nodes nodes, bool clearable)
{
    FieldType t;
    t.type = ValueType::Reference;
    t.ref = Target::Node;
    t.model = std::move(model);
    t.nodes = nodes;
    t.storage = Storage::Hash;
    t.clearable = clearable;
    return t;
}

bool contains(const std::string &s, const char *part)
{
    return s.find(part) != std::string::npos;
}

// "name (HASH)" -> {name, HASH}; else {text, ""}
std::pair<std::string, std::string> split_label(const std::string &text)
{
    std::string t = trim(text);
    if (t.size() >= 11 && t.back() == ')') {
        std::size_t open = t.size() - 10;
        if (t[open] == '(' && is_hex8(t.substr(open + 1, 8)))
            return {trim(t.substr(0, open)), t.substr(open + 1, 8)};
    }
    return {t, std::string()};
}

std::string upper(std::string s)
{
    for (char &c : s)
        if (c >= 'a' && c <= 'f')
            c = char(c - 'a' + 'A');
    return s;
}

// A model's / rigid model's node or material field (`model`: the model resolved).
FieldType model_field(const KeyPath &path, const std::string &model)
{
    const std::string &table = path[0], &key = path.back();
    if (table == "nodes" && path.size() == 3) {
        if (key == "parent")
            return node_ref(model, Nodes::All, false);
        if (key == "offset" || key == "rotation") {
            FieldType t = vector_type({"X", "Y", "Z"});
            t.step = key == "offset" ? 0.005 : 1;   // m, degrees
            return t;
        }
    }
    if (table == "materials" && path.size() == 3) {
        if (key == "shader" || key == "surface")
            return name_type(false);
        if (key == "flags")
            return simple(ValueType::Flags);
        if (key == "textures") {
            FieldType t = simple(ValueType::List);
            t.names = true;
            return t;
        }
        if (key == "colours")
            return vector_type({"R", "G", "B", "R", "G", "B", "R", "G", "B", "R", "G", "B"}, 3,
                               {"diffuse", "specular", "ambient", "emissive"});
        if (key == "scalars") {   // raw words
            FieldType t = vector_type({"opacity", "spec. power", "reflection", "IOR"}, 2);
            t.integer = true;
            t.min = 0;
            t.max = 4294967295.0;
            return t;
        }
        if (key == "v40")
            return vector_type({"0", "1", "2", "3"}, 4);
        if (key == "uv")
            return vector_type({"0", "1", "2", "3", "4"}, 5);
        if (key == "blender_material" || key == "copy_stock" || key == "from_model" || key == "wad")
            return simple(ValueType::String);
    }
    return {};
}

}  // namespace

// ---- typed values ---------------------------------------------------------------------------

std::int64_t field_int(const Field &f)
{
    const Value &v = f.data;
    if (v.is_int())
        return v.i;
    if (v.is_bool())
        return v.b;
    if (v.is_float())
        return std::llround(v.f);
    if (v.is_string() && is_hex8(v.s))
        return std::int64_t(hash_of(v.s));
    return 0;
}

double field_number(const Field &f, std::size_t k)
{
    if (f.data.is_array() && k < f.data.arr.size())
        return f.data.arr[k].number();
    return 0;
}

std::string int_text(std::int64_t v) { return toml_inline(Value::integer(v)); }
std::string float_text(double v) { return toml_inline(Value::real(v)); }
std::string bool_text(bool v) { return v ? "true" : "false"; }
std::string string_text(const std::string &s) { return toml_inline(Value::string(s)); }

std::string vector_text(const Field &f, const std::vector<std::pair<std::size_t, double>> &set)
{
    std::size_t n = f.type.labels.size();
    Value out = Value::array();
    for (std::size_t k = 0; k < n; k++)
        out.arr.push_back(f.data.is_array() && k < f.data.arr.size() ? f.data.arr[k]
                                                                      : f.type.integer ? Value::integer(0) : Value::real(0));
    for (const auto &[k, v] : set)
        if (k < n)
            out.arr[k] = f.type.integer ? Value::integer(std::llround(v)) : Value::real(v);
    return toml_inline(out);
}

std::string list_text(const std::string &comma_separated)
{
    Value out = Value::array();
    std::size_t p = 0;
    while (p <= comma_separated.size()) {
        std::size_t c = comma_separated.find(',', p);
        if (c == std::string::npos)
            c = comma_separated.size();
        std::string item = split_label(comma_separated.substr(p, c - p)).first;
        if (!item.empty())
            out.arr.push_back(Value::string(item));
        p = c + 1;
    }
    return toml_inline(out);
}

std::string list_edit_text(const Field &f)
{
    if (f.type.names && !f.display.empty())
        return f.display;
    std::string out;
    if (f.data.is_array())
        for (const Value &v : f.data.arr)
            out += (out.empty() ? "" : ", ") + (v.is_string() ? v.s : toml_inline(v));
    return out;
}

bool flag_set(const Field &f, const std::string &flag)
{
    const MaterialFlag *m = material_flag(flag);
    if (!m)
        return false;
    try {
        return (material_flags_word(f.data) & m->mask) == m->value;
    } catch (const std::exception &) {
        return false;
    }
}

std::string flags_text(const Field &f, const std::string &flag, bool on)
{
    const MaterialFlag *m = material_flag(flag);
    std::uint32_t word = 0;
    try {
        word = material_flags_word(f.data);
    } catch (const std::exception &) {
        // not canonical: start from the named flags only
    }
    if (m) {
        if (on)
            word = (word & ~std::uint32_t(m->mask)) | m->value;
        else if ((word & m->mask) == m->value)
            word &= ~std::uint32_t(m->mask);
    }
    return toml_inline(material_flags_names(word));
}

NameParts item_parts(const Field &f, const Value &item)
{
    NameParts out;
    std::string v = item.is_string() ? trim(item.s) : std::string();
    bool hashed = f.type.type == ValueType::Name || f.type.storage == Storage::Hash || f.type.storage == Storage::TemplateId;
    if (v.empty() || (hashed && is_hex8(v) && hash_of(v) == 0)) {
        out.none = true;
        return out;
    }
    if (!hashed) {   // a name, a path
        out.name = v;
        return out;
    }
    out.hash = hex8(hash_of(v));
    if (!is_hex8(v))
        out.name = v;   // written as a name
    return out;
}

NameParts name_parts(const Field &f)
{
    NameParts out = item_parts(f, f.data);
    if (!out.none && !out.hash.empty() && !f.display.empty()) {   // "name (HASH)", annotated
        auto [name, hex] = split_label(f.display);
        if (!hex.empty())
            out.name = name;
    }
    return out;
}

std::vector<std::string> list_items(const Field &f)
{
    std::vector<std::string> out;
    if (f.data.is_array())
        for (const Value &v : f.data.arr)
            out.push_back(v.is_string() ? v.s : toml_inline(v));
    return out;
}

std::string strings_text(const std::vector<std::string> &items)
{
    Value out = Value::array();
    for (const std::string &s : items)
        out.arr.push_back(Value::string(s));
    return toml_inline(out);
}

std::string clear_text(const PropertyRow &f)
{
    // a hash / id is unbound as 0, a name / path / component as the empty string
    bool hashed = f.type.type == ValueType::Name || f.type.storage == FieldType::Storage::Hash ||
                  f.type.storage == FieldType::Storage::TemplateId;
    return string_text(hashed ? "00000000" : "");
}

// ---- Document ------------------------------------------------------------------------------

std::string Document::name_text(const std::string &typed) const
{
    std::string v = split_label(typed).first;
    if (v.empty())
        throw std::runtime_error("a name or 8 hex digits");
    return string_text(is_hex8(v) ? upper(v) : v);
}

std::string Document::reference_value(const Field &f, const BrowserEntry &picked) const
{
    switch (f.type.storage) {
    case Storage::TemplateId: {
        // a stock template, or ours overriding one: the stock id; else ours: its `id`
        const World *w = project_->world();
        if (w && w->names.count(picked.name)) {
            const std::vector<std::uint32_t> &ids = w->names.at(picked.name);
            if (ids.size() != 1)
                throw std::runtime_error(std::to_string(ids.size()) + " stock templates are named " + toml_string(picked.name));
            return hex8(ids.front());
        }
        const Asset *a = project_->assets_->by_file(picked.id);
        const Value *id = a ? a->get("id") : nullptr;
        if (!id || !id->is_string())
            throw std::runtime_error(picked.name + " has no template id");
        return id->s;
    }
    case Storage::FragmentPath: {
        std::string p = picked.id;
        if (p.size() > 5 && p.compare(p.size() - 5, 5, ".toml") == 0)
            p.resize(p.size() - 5);
        return p;
    }
    default:
        return picked.name;   // a model by its name (hashed by the build), an inherited asset
    }
}

std::vector<std::string> Document::node_hosts(const Field &f) const
{
    if (!f.type.model.empty())
        return {f.type.model};
    std::vector<std::string> own, ours, out;
    try {   // the template's own model
        const Table &r = resolve_target();
        if (const Table *mn = r.table(Key::of("ModelName")))
            if (const Entry *m = mn->find(Key::of_hash(hash_of("Model"))); m && !m->is_table() && m->value.is_string()) {
                std::uint32_t h = hash_of(m->value.s);
                if (h) {
                    const std::string *n = project_->names_.find(h);
                    own.push_back(n ? *n : hex8(h));
                }
            }
    } catch (const std::exception &) {
        // doesn't resolve: no own model
    }
    for (const Asset *a : project_->assets_->overrides())
        ours.push_back(a->name);
    // a remote hardpoint is on the wearer (ours: the player models), others on the template's own model
    bool remote = contains(f.path.back(), "Remote");
    for (const auto *list : remote ? std::array{&ours, &own} : std::array{&own, &ours})
        for (const std::string &m : *list)
            if (std::find(out.begin(), out.end(), m) == out.end())
                out.push_back(m);
    return out;
}

ModelNodes Document::nodes_of(const std::string &model) const
{
    const Asset *t = target();
    if (t && t->kind() == "model" && t->name == model)
        return model_nodes();
    try {
        return project_->peek("model", model)->model_nodes();
    } catch (const std::exception &) {
        return {};
    }
}

std::vector<std::string> Document::parent_components() const
{
    std::vector<std::string> out;
    const Value *inh = layer_ ? layer_->get({"inherits"}) : nullptr;
    if (!inh || !inh->is_string() || kind() != "template")
        return out;
    try {
        std::unique_ptr<Document> parent = project_->peek("template", inh->s);
        for (const TemplateComponent &c : parent->template_components())
            if (!c.path.empty())
                out.push_back(c.name);
    } catch (const std::exception &) {
        // no such parent
    }
    return out;
}

std::string Document::link_of(const Field &f, const Value &v) const
{
    if (!v.is_string() || f.type.ref != Target::Asset)
        return {};
    switch (f.type.storage) {
    case Storage::AssetName: {
        const std::string &kind = f.type.kinds.empty() ? std::string() : f.type.kinds.front();
        const Asset *ours = project_->assets_->find(v.s, kind);
        if (ours && ours->file != file())
            return ours->file;
        bool stock = kind == "model" ? project_->stock_models_.count(hash_of(v.s)) > 0
                                     : (project_->world() && project_->world()->names.count(v.s));
        return stock ? StockRef{kind, v.s}.id() : std::string();
    }
    case Storage::FragmentPath: {
        const Asset *a = project_->assets_->find_fragment(v.s);
        return a ? a->file : std::string();
    }
    default:
        return v == f.data ? f.link : std::string();   // annotated (REFERENCES)
    }
}

void Document::show_node(const Field &f, const std::string &node) const
{
    std::string model = f.type.model;
    const Asset *t = target();
    Document *d = nullptr;
    if (t && t->name == model)
        d = project_->find(file());   // this document (a fragment: shown on its host)
    else if (const Asset *a = project_->assets_->find(model, "model"))
        d = project_->find(a->file);
    else
        d = project_->find(StockRef{"model", model}.id());
    if (d)
        d->select_node(node);
}

const std::vector<Field> &Document::file_fields() const
{
    if (!file_fields_)
        file_fields_ = make_file_fields();
    return *file_fields_;
}

std::vector<Field> Document::make_file_fields() const
{
    std::vector<Field> out;
    if (!layer_)
        return out;
    std::string k = kind();
    bool inherits = k == "model" || k == "template";
    for (const std::string &m : meta_keys()) {
        const Value *v = layer_->get({m});
        // include / remove offered where the file has none yet (remove: a template's components)
        if (!v && !(inherits && (m == "include" || (m == "remove" && k == "template"))))
            continue;
        Field f;
        f.name = m;
        f.path = {m};
        f.data = v ? *v : Value::array();
        f.value = toml_inline(f.data);
        f.origin = Origin::ThisLayer;
        f.source = file();
        f.editable = m != "kind";
        type_field(f);
        out.push_back(std::move(f));
    }
    return out;
}

void Document::type_field(Field &f) const
{
    if (f.path.empty())
        return;
    const Asset *tg = target();
    std::string k = tg ? tg->kind() : kind();
    const std::string &key = f.path.back();
    if (f.path.size() == 1) {   // a file's own meta keys
        std::string own = kind();
        if (key == "kind") {
            f.type = simple(ValueType::String);
        } else if (key == "inherits") {
            f.type = asset_ref({own}, Storage::AssetName, false);
        } else if (key == "include") {
            f.type = asset_ref({own + "_fragment"}, Storage::FragmentPath, false);
            f.type.type = ValueType::References;
            f.type.ordered = true;
        } else if (key == "remove") {
            f.type.type = ValueType::References;
            f.type.ref = Target::Component;
            f.type.storage = Storage::ComponentName;
        } else if (key == "wad") {
            f.type = simple(ValueType::Choice);
            f.type.options = project_->wads();
        } else if (key == "id") {
            f.type = name_type(false);
        }
        return;
    }
    if (k == "model" || k == "rigid_model") {
        f.type = model_field(f.path, tg ? tg->name : std::string());
        if (f.type.type == ValueType::List && f.type.names && f.data.is_array()) {
            f.display.clear();
            for (const Value &v : f.data.arr)
                f.display += (f.display.empty() ? "" : ", ") + (v.is_string() ? project_->names_.label(v.s) : toml_inline(v));
        }
        return;
    }
    if (k != "template")
        return;
    const World *w = project_->world();
    const Comp *c = w ? w->comp(f.path[0]) : nullptr;
    if (!c)
        return;
    std::uint32_t h = hash_of(key);
    auto it = c->by_hash.find(h);
    if (it == c->by_hash.end())
        return;
    auto [type, off] = it->second;
    if (off >> 24) {   // a bitfield
        std::uint32_t width = off >> 24;
        f.type = width == 1 ? simple(ValueType::Bool) : int_type(0, std::ldexp(1.0, int(width)) - 1);
        return;
    }
    switch (type) {
    case 1: f.type = int_type(-128, 127); break;
    case 2: f.type = int_type(0, 255); break;
    case 3: f.type = int_type(-32768, 32767); break;
    case 4: f.type = int_type(0, 65535); break;
    case 5:
        f.type = int_type(-2147483648.0, 2147483647.0);
        // a hash in a signed field: named for display only (the edit stays a number)
        if (std::int64_t v = field_int(f); v <= -0x10000 || v >= 0x10000)
            if (const std::string *n = project_->names_.find(std::uint32_t(v)))
                f.display = *n + " (" + hex8(std::uint32_t(v)) + ")";
        break;
    case 6:   // u32: names, hashes, template ids; a few ARGB colours (raw text)
        if (key.find("Color") != std::string::npos || key.find("Cube") != std::string::npos)
            f.type = simple(ValueType::Text);
        else if (c->name == "ModelName" && key == "Model")
            f.type = asset_ref({"model", "rigid_model"}, Storage::Hash, true);
        else if (ends_with(key, "Template") || ends_with(key, "Guid") || ends_with(key, "TemplateId") ||
                 h == 0x54704554)   // a link component's child template (unnamed field)
            f.type = asset_ref({"template"}, Storage::TemplateId, true);
        else if (contains(key, "Hardpoint") || contains(key, "HardPoint"))
            f.type = node_ref("", Nodes::Hardpoints, true);
        else if (contains(key, "Bone"))
            f.type = node_ref("", Nodes::Bones, true);
        else
            f.type = name_type(true);
        break;
    case 7: f.type = simple(ValueType::Float); break;
    case 8: f.type = simple(ValueType::String); break;
    case 9:   // an enum (tdb_enums.cpp: the code's readers); unmapped: a u32
        if (const EnumType *e = w->field_enum(c->name, h)) {
            if (e->name == "BoolEnum") {
                f.type = simple(ValueType::Bool);
            } else {
                f.type = simple(ValueType::Enum);
                f.type.enum_name = e->name;
                for (const EnumType::Item &item : e->values)
                    f.type.choices.emplace_back(item.name, std::int64_t(std::uint32_t(item.value)));
            }
        } else {
            f.type = int_type(0, 4294967295.0);
        }
        f.display.clear();   // small values aren't names
        break;
    case 10: f.type = vector_type({"X", "Y", "Z"}); break;
    case 11: f.type = vector_type({"X", "Y", "Z", "serial", "q0", "q1", "q2", "q3"}, 4, {"position", "rotation"}); break;
    default: break;
    }
}

}  // namespace mc2vr::editor
