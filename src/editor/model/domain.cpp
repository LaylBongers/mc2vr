// The domain views of a Document (docs/editor.md "Domain views"): a model's node hierarchy and
// materials, a template's components, built on the resolved asset (provenance per value).
#include <algorithm>
#include <optional>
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
        const Comp::Field *cf = c->field(c->field_hash(f.path.back()));
        return cf ? cf->order() : ~0ull;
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

const Resolved<ModelNodes> &Document::model_nodes() const
{
    if (!nodes_)
        nodes_ = make_model_nodes();
    return *nodes_;
}

const Resolved<std::vector<ModelMaterial>> &Document::model_materials() const
{
    if (!materials_)
        materials_ = make_model_materials();
    return *materials_;
}

const Resolved<std::vector<TemplateComponent>> &Document::template_components() const
{
    if (!components_)
        components_ = make_template_components();
    return *components_;
}

Resolved<ModelNodes> Document::make_model_nodes() const
{
    Resolved<ModelNodes> result;
    ModelNodes &out = result.value;
    const Asset *t = target();
    if (!t) {
        result.error = file() + " is included by no asset: nothing to resolve it on";
        return result;
    }
    if (t->kind() == "rigid_model") {
        // the model's one node (named after the asset), then the file's [nodes.*] hardpoints
        // (`parent` omitted: that node)
        std::string root = t->name;
        ModelNode rn;
        rn.name = root;
        rn.hash = hash_of(root);
        rn.label = label_of(rn.name, rn.hash);
        rn.origin = Origin::ThisLayer;
        rn.source = file();
        out.nodes.push_back(std::move(rn));
        out.roots.push_back(0);
        for (const Hardpoint &h : hardpoints()) {
            ModelNode n;
            n.name = h.name;
            n.hash = hash_of(h.name);
            n.label = label_of(n.name, n.hash);
            n.kind = NodeKind::Hardpoint;
            n.origin = Origin::ThisLayer;
            n.source = file();
            n.editable = editable();
            n.offset = h.offset;
            n.rotation = h.rotation;
            for (const char *k : {"parent", "offset", "rotation"}) {
                const Value *v = layer_ ? layer_->get({"nodes", h.name, k}) : nullptr;
                if (!v && std::string(k) == "parent")
                    continue;
                Field f;
                f.name = k;
                f.path = {"nodes", h.name, k};
                f.data = v ? *v : Value::array({Value::integer(0), Value::integer(0), Value::integer(0)});
                f.value = toml_inline(f.data);
                annotate(f, f.data);
                f.origin = Origin::ThisLayer;
                f.source = file();
                f.editable = editable();
                f.locked = !editable() ? STOCK_LOCKED : "";
                type_field(f);
                n.fields.push_back(std::move(f));
            }
            out.nodes.push_back(std::move(n));
        }
        for (std::size_t i = 1; i < out.nodes.size(); i++) {
            const Hardpoint &h = hardpoints()[i - 1];
            int p = h.parent.empty() || h.parent == t->name ? 0 : out.find(h.parent);
            if (p == int(i) || p < 0)
                p = 0;
            out.nodes[i].parent = p;
            out.nodes[std::size_t(p)].children.push_back(int(i));
        }
        return result;
    }
    if (t->kind() != "model")
        return result;
    const Table *r = nullptr;
    try {
        r = &resolve_target();
    } catch (const std::exception &e) {
        result.error = e.what();
        return result;
    }
    const Table *nodes = r->table(Key::of("nodes"));
    if (!nodes)
        return result;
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
    return result;
}

Resolved<std::vector<ModelMaterial>> Document::make_model_materials() const
{
    Resolved<std::vector<ModelMaterial>> result;
    std::vector<ModelMaterial> &out = result.value;
    const Asset *t = target();
    if (!t)
        return result;
    if (t->kind() == "rigid_model") {
        // not inherited: the file's own materials
        const Value *mats = layer_ ? layer_->get({"materials"}) : nullptr;
        if (!mats || !mats->is_table())
            return result;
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
        return result;
    }
    if (t->kind() != "model")
        return result;
    const Table *r = nullptr;
    try {
        r = &resolve_target();
    } catch (const std::exception &e) {
        result.error = e.what();
        return result;
    }
    const Table *mats = r->table(Key::of("materials"));
    if (!mats)
        return result;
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
    return result;
}

Resolved<std::vector<TemplateComponent>> Document::make_template_components() const
{
    Resolved<std::vector<TemplateComponent>> result;
    std::vector<TemplateComponent> &out = result.value;
    const Table *r = nullptr;
    try {
        r = &resolve_target();
    } catch (const std::exception &e) {
        result.error = e.what();
        return result;
    }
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
        c.overridden = ct.touched();
        c.multi_row = ct.rows;
        c.editable = editable() && comp && !comp->opaque;
        if (ct.rows) {
            std::optional<Value> fresh;   // every field at zero: the ones a row doesn't write
            if (c.editable)
                fresh = new_row(e.name);
            for (const Entry &re : ct.items) {
                TemplateRow row;
                row.name = "[" + re.key.text() + "]";
                row.path = {e.name, re.key.text()};
                row.index = c.rows.size();
                if (re.is_table()) {
                    row.origin = origin_of(re.table->source);
                    row.source = re.table->source ? re.table->source->label : std::string();
                    // a row field's edit restates the rows (Document::set_value)
                    fields_of(*re.table, row.path, c.editable, row.fields);
                    if (fresh)   // an authored row leaves out fields: zero in the row written
                        for (const auto &[name, v] : fresh->table) {
                            std::uint32_t h = comp->field_hash(name);
                            if (re.table->contains(Key::of_hash(h)))
                                continue;
                            Field f;
                            f.name = name;
                            f.path = {e.name, re.key.text(), name};
                            f.data = v;
                            f.value = toml_inline(v);
                            annotate(f, v);
                            f.origin = row.origin;
                            f.source = row.source;
                            f.editable = true;
                            type_field(f);
                            row.fields.push_back(std::move(f));
                        }
                } else {
                    row.fields.push_back(field_of(re, row.path, false));
                }
                lock(row.fields, "Not editable here");
                order_fields(row.fields, comp);
                c.rows.push_back(std::move(row));
            }
        } else {
            fields_of(ct, c.path, true, c.fields);
            if (comp && comp->mod)   // ours: the fields no layer sets, at their definition's defaults
                for (const ComponentDef::Field &df : comp->mod->fields) {
                    if (ct.contains(Key::of_hash(comp->field_hash(df.name))))
                        continue;
                    Field f;
                    f.name = df.name;
                    f.path = {e.name, df.name};
                    f.data = df.default_value;
                    f.value = toml_inline(df.default_value);
                    f.origin = Origin::Stock;
                    f.source = comp->mod->file + " (default)";
                    f.editable = c.editable;
                    type_field(f);
                    c.fields.push_back(std::move(f));
                }
            order_fields(c.fields, comp);
        }
        out.push_back(std::move(c));
    }
    return result;
}

}  // namespace mc2vr::editor
