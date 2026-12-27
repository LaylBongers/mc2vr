// The domain views of a Document (docs/editor.md "Domain views"): a model's node hierarchy and
// materials, a template's components, built on the resolved asset (provenance per value).
#include <algorithm>
#include <functional>
#include <set>

#include "assets/model.hpp"
#include "assets/templates.hpp"
#include "assets/toml_writer.hpp"
#include "editor/model/project.hpp"

namespace mc2vr::editor {

using namespace assets;

namespace {

std::uint32_t key_hash(const Key &k)
{
    return k.is_hash ? k.hash : hash_of(k.str);
}

std::string label_of(const std::string &name, std::uint32_t hash)
{
    return is_hex8(name) ? name : name + " (" + hex8(hash) + ")";
}

// Why the fields that aren't editable aren't (a stock document's say so already).
void lock(std::vector<Field> &fields, const std::string &why)
{
    for (Field &f : fields)
        if (!f.editable && f.locked.empty())
            f.locked = why;
}

// Fields in a natural order: the named keys first, in that order, then the rest as they are.
void order_fields(std::vector<Field> &fields, std::initializer_list<const char *> first)
{
    auto rank = [&](const Field &f) {
        int i = 0;
        for (const char *k : first) {
            if (f.path.back() == k)
                return i;
            i++;
        }
        return i;
    };
    std::stable_sort(fields.begin(), fields.end(), [&](const Field &a, const Field &b) { return rank(a) < rank(b); });
}

// A template component's fields in the schema's row order (byte offset, then bit); unknown keys last.
void order_fields(std::vector<Field> &fields, const Comp *c)
{
    if (!c)
        return;
    auto rank = [&](const Field &f) -> std::uint64_t {
        auto it = c->by_hash.find(hash_of(f.path.back()));
        if (it == c->by_hash.end())
            return ~0ull;
        std::uint32_t off = it->second.second;
        return off >> 24 ? (std::uint64_t(off & 0xFFFF) << 8) | ((off >> 16) & 0xFF) : std::uint64_t(off) << 8;
    };
    std::stable_sort(fields.begin(), fields.end(), [&](const Field &a, const Field &b) { return rank(a) < rank(b); });
}

std::array<double, 3> vec3(const Table &t, const char *key)
{
    std::array<double, 3> out{0, 0, 0};
    const Entry *e = t.find(Key::of(key));
    if (e && !e->is_table() && e->value.is_array())
        for (std::size_t k = 0; k < 3 && k < e->value.arr.size(); k++)
            if (e->value.arr[k].is_number())
                out[k] = e->value.arr[k].number();
    return out;
}

}  // namespace

int ModelNodes::find(const std::string &name) const
{
    if (name.empty())
        return -1;
    std::uint32_t h = hash_of(name);
    for (std::size_t i = 0; i < nodes.size(); i++)
        if (nodes[i].hash == h)
            return int(i);
    return -1;
}

namespace {

// A memoized view: built once (with the error_ it sets) until forgotten; error_ as when built.
template <class T, class Make>
const T &memo(std::optional<T> &value, std::string &error, std::string &error_now, Make make)
{
    if (!value) {
        value = make();
        error = error_now;
    }
    error_now = error;
    return *value;
}

}  // namespace

const ModelNodes &Document::model_nodes() const
{
    return memo(nodes_.value, nodes_.error, error_, [this] { return make_model_nodes(); });
}

const std::vector<ModelMaterial> &Document::model_materials() const
{
    return memo(materials_.value, materials_.error, error_, [this] { return make_model_materials(); });
}

const std::vector<TemplateComponent> &Document::template_components() const
{
    return memo(components_.value, components_.error, error_, [this] { return make_template_components(); });
}

ModelNodes Document::make_model_nodes() const
{
    ModelNodes out;
    error_.clear();
    const Asset *t = target();
    if (!t) {
        error_ = file() + " is included by no asset: nothing to resolve it on";
        return out;
    }
    if (t->kind() != "model")
        return out;
    const Table *r = nullptr;
    try {
        r = &resolve_target();
    } catch (const std::exception &e) {
        error_ = e.what();
        return out;
    }
    const Table *nodes = r->table(Key::of("nodes"));
    if (!nodes)
        return out;
    const std::map<std::uint32_t, bool> &bones = stock_bones(*t);
    std::set<std::string> ours;   // the layer's hardpoints
    for (const Hardpoint &h : hardpoints())
        ours.insert(h.name);
    std::vector<std::string> parents;
    for (const Entry &e : nodes->items) {
        if (!e.is_table())
            continue;
        const Table &nt = *e.table;
        ModelNode n;
        n.name = e.name;
        n.hash = key_hash(e.key);
        n.label = label_of(n.name, n.hash);
        auto b = bones.find(n.hash);
        n.kind = b != bones.end() && b->second ? NodeKind::Bone : NodeKind::Hardpoint;
        n.origin = origin_of(nt.source);
        n.source = nt.source ? nt.source->label : std::string();
        n.editable = editable() && n.kind == NodeKind::Hardpoint && ours.count(n.name);
        n.offset = vec3(nt, "offset");
        n.rotation = vec3(nt, "rotation");
        fields_of(nt, {"nodes", e.name}, n.editable, n.fields);
        if (n.editable)   // a hardpoint's transform is shown (and set) even where it isn't written
            for (const char *k : {"offset", "rotation"}) {
                bool has = false;
                for (const Field &f : n.fields)
                    has = has || (f.path.size() == 3 && f.path[2] == k);
                if (has)
                    continue;
                Field f;
                f.name = k;
                f.path = {"nodes", e.name, k};
                f.data = Value::array({Value::integer(0), Value::integer(0), Value::integer(0)});
                f.value = "[0, 0, 0]";
                f.origin = n.origin;
                f.source = n.source;
                f.editable = true;
                type_field(f);
                n.fields.push_back(std::move(f));
            }
        order_fields(n.fields, {"parent", "offset", "rotation"});
        const Entry *p = nt.find(Key::of("parent"));
        parents.push_back(p && !p->is_table() && p->value.is_string() ? p->value.s : std::string());
        out.nodes.push_back(std::move(n));
    }
    // parents by name hash (a hardpoint may name a node after it: a later layer's)
    for (std::size_t i = 0; i < out.nodes.size(); i++) {
        int p = parents[i].empty() ? -1 : out.find(parents[i]);
        if (p == int(i))
            p = -1;
        out.nodes[i].parent = p;
        if (p < 0)
            out.roots.push_back(int(i));
        else
            out.nodes[std::size_t(p)].children.push_back(int(i));
    }
    return out;
}

std::vector<ModelMaterial> Document::make_model_materials() const
{
    std::vector<ModelMaterial> out;
    error_.clear();
    const Asset *t = target();
    if (!t)
        return out;
    if (t->kind() == "rigid_model") {
        // not inherited: the file's own materials
        const Value *mats = layer_ ? layer_->get({"materials"}) : nullptr;
        if (!mats || !mats->is_table())
            return out;
        for (const auto &[name, m] : sorted(*mats).table) {
            ModelMaterial mm;
            mm.name = name;
            mm.label = name;
            mm.origin = Origin::ThisLayer;
            mm.source = file();
            if (m.is_table())
                for (const auto &[key, v] : sorted(m).table) {
                    Field f;
                    f.name = key;
                    f.path = {"materials", name, key};
                    f.value = toml_inline(v);
                    f.data = v;
                    annotate(f, v);
                    f.origin = Origin::ThisLayer;
                    f.source = file();
                    f.editable = !v.is_table() && editable();
                    f.locked = !editable() ? STOCK_LOCKED : v.is_table() ? "Edit in the Raw view" : "";
                    type_field(f);
                    mm.fields.push_back(std::move(f));
                }
            order_fields(mm.fields, {"blender_material", "copy_stock", "from_model", "wad", "shader", "surface", "flags", "textures"});
            out.push_back(std::move(mm));
        }
        return out;
    }
    if (t->kind() != "model")
        return out;
    const Table *r = nullptr;
    try {
        r = &resolve_target();
    } catch (const std::exception &e) {
        error_ = e.what();
        return out;
    }
    const Table *mats = r->table(Key::of("materials"));
    if (!mats)
        return out;
    for (const Entry &e : mats->items) {
        if (!e.is_table())
            continue;
        ModelMaterial mm;
        mm.name = e.name;
        mm.label = label_of(e.name, key_hash(e.key));
        mm.origin = origin_of(e.table->source);
        mm.source = e.table->source ? e.table->source->label : std::string();
        fields_of(*e.table, {"materials", e.name}, true, mm.fields);
        order_fields(mm.fields, {"shader", "surface", "flags", "textures"});
        out.push_back(std::move(mm));
    }
    return out;
}

std::vector<TemplateComponent> Document::make_template_components() const
{
    std::vector<TemplateComponent> out;
    error_.clear();
    const Table *r = nullptr;
    try {
        r = &resolve_target();
    } catch (const std::exception &e) {
        error_ = e.what();
        return out;
    }
    std::function<bool(const Table &)> touched = [&](const Table &tb) {
        if (!tb.source_stock())
            return true;
        for (const Entry &e : tb.items)
            if (e.is_table() ? touched(*e.table) : (e.source && !e.source->stock))
                return true;
        return false;
    };
    for (const Entry &e : r->items) {
        if (!e.is_table())
            continue;   // a top-level leaf: not a component
        const Table &ct = *e.table;
        const World *w = project_->world();
        const Comp *comp = w ? w->comp(e.name) : nullptr;
        TemplateComponent c;
        c.name = e.name;
        c.path = {e.name};
        c.origin = origin_of(ct.source);
        c.source = ct.source ? ct.source->label : std::string();
        c.overridden = touched(ct);
        c.multi_row = ct.rows;
        if (ct.rows) {
            for (const Entry &re : ct.items) {
                TemplateRow row;
                row.name = "[" + re.key.text() + "]";
                row.path = {e.name, re.key.text()};
                if (re.is_table()) {
                    row.origin = origin_of(re.table->source);
                    row.source = re.table->source ? re.table->source->label : std::string();
                    // rows are set whole in a file: their fields aren't editable one by one
                    fields_of(*re.table, row.path, false, row.fields);
                } else {
                    row.fields.push_back(field_of(re, row.path, false));
                }
                lock(row.fields, "Rows are set whole in the file");
                order_fields(row.fields, comp);
                c.rows.push_back(std::move(row));
            }
        } else {
            fields_of(ct, c.path, true, c.fields);
            order_fields(c.fields, comp);
        }
        out.push_back(std::move(c));
    }
    return out;
}

}  // namespace mc2vr::editor
