// A Document's structure edits (docs/editor.md "Structure edits"): hardpoints added to and removed
// from a model layer, a template's multi-row components set row by row (rows are set whole in a
// file: every edit restates the resolved rows into the layer) and components added. Each is one
// layer edit through Document::apply: checked by resolving / building, one undo step.
#include <algorithm>

#include "assets/templates.hpp"
#include "editor/model/project.hpp"

namespace mc2vr::editor {

using namespace assets;

namespace {

Value zero_vec3()
{
    return Value::array({Value::real(0), Value::real(0), Value::real(0)});
}

}  // namespace

void Document::add_hardpoint(const std::string &name, const std::string &parent)
{
    require_editable();
    std::string k = kind();
    if (k != "model" && k != "model_fragment" && k != "rigid_model")
        throw AssetError("hardpoints belong to models");
    if (name.empty())
        throw AssetError("a hardpoint needs a name");
    if (parent.empty())
        throw AssetError("a hardpoint needs a parent node");
    const Resolved<ModelNodes> &nodes = model_nodes();
    if (!nodes.error.empty())
        throw AssetError(nodes.error);
    if (nodes.value.find(name) >= 0)
        throw AssetError("the model already has a node " + name);
    if (nodes.value.find(parent) < 0)
        throw AssetError("the model has no node " + parent);
    Value next = layer_->data();
    Value hp = Value::make_table({{"offset", zero_vec3()}, {"parent", Value::string(parent)}, {"rotation", zero_vec3()}});
    if (k == "rigid_model" && nodes.value.find(parent) == 0)
        hp = Value::make_table({{"offset", zero_vec3()}, {"rotation", zero_vec3()}});   // the model's one node: no parent
    set_value_at(next, {"nodes", name}, std::move(hp));
    apply(std::move(next));
    select_node(name);
}

void Document::remove_hardpoint(const std::string &name)
{
    require_editable();
    if (!layer_->get({"nodes", name}))
        throw AssetError(name + " isn't a hardpoint of " + file());
    Value next = layer_->data();
    erase_value_at(next, {"nodes", name});
    if (const Value *n = value_at(next, {"nodes"}); n && n->is_table() && n->table.empty())
        erase_value_at(next, {"nodes"});   // no empty [nodes] left behind
    apply(std::move(next));
}

bool Document::multi_row(const std::string &component) const
{
    std::string k = kind();
    if (k != "template" && k != "template_fragment")
        return false;
    const World *w = project_->world();
    return w && w->multi.count(component) > 0;
}

std::vector<Value> Document::rows(const std::string &component) const
{
    std::vector<Value> out;
    const Table *ct = resolve_target().table(Key::of(component));
    if (!ct)
        return out;
    for (const Entry &re : ct->items) {
        if (!re.is_table())
            continue;
        Value row = Value::make_table();
        for (const Entry &f : re.table->items)
            if (!f.is_table())
                row.set(f.name, f.value);
        out.push_back(std::move(row));
    }
    return out;
}

void Document::set_rows(const std::string &component, std::vector<Value> rows)
{
    require_editable();
    if (!multi_row(component))
        throw AssetError(component + " isn't a multi-row component");
    Value next = layer_->data();
    set_value_at(next, {component}, Value::array(std::move(rows)));
    apply(std::move(next));
}

Value Document::new_row(const std::string &component) const
{
    const World *w = project_->world();
    const Comp *c = w ? w->comp(component) : nullptr;
    if (!c)
        throw AssetError(component + " isn't a component of the template database");
    Value row = Value::make_table();
    for (auto &[h, v] : c->decode(Bytes(c->row_size, 0))) {
        const Comp::Field *f = c->field(h);
        if (f && f->type == 11 && !f->width())   // a pose: pos3, serial, quat4 at identity
            v.arr[7] = Value::real(1);
        row.set(c->field_name(h, project_->names_.map()), std::move(v));
    }
    return row;
}

void Document::add_row(const std::string &component)
{
    std::vector<Value> rs = rows(component);
    rs.push_back(new_row(component));
    set_rows(component, std::move(rs));
}

void Document::remove_row(const std::string &component, std::size_t index)
{
    std::vector<Value> rs = rows(component);
    if (index >= rs.size())
        throw AssetError(component + " has no row " + std::to_string(index));
    rs.erase(rs.begin() + std::ptrdiff_t(index));
    set_rows(component, std::move(rs));
}

void Document::move_row(const std::string &component, std::size_t index, std::size_t to)
{
    std::vector<Value> rs = rows(component);
    if (index >= rs.size() || to >= rs.size())
        throw AssetError(component + ": no such row");
    Value row = std::move(rs[index]);
    rs.erase(rs.begin() + std::ptrdiff_t(index));
    rs.insert(rs.begin() + std::ptrdiff_t(to), std::move(row));
    set_rows(component, std::move(rs));
}

std::vector<std::string> Document::addable_components() const
{
    std::vector<std::string> out;
    const World *w = project_->world();
    std::string k = kind();
    if (!w || (k != "template" && k != "template_fragment"))
        return out;
    const Table &r = resolve_target();
    for (const Comp &c : w->comps)
        if (!c.opaque && !r.contains(Key::of(c.name)))
            out.push_back(c.name);
    for (const std::string &t : w->bits_order)
        if (!w->comp(t) && !r.contains(Key::of(t)))
            out.push_back(t);
    std::sort(out.begin(), out.end());
    return out;
}

void Document::add_component(const std::string &component)
{
    require_editable();
    std::vector<std::string> can = addable_components();
    if (std::find(can.begin(), can.end(), component) == can.end())
        throw AssetError(component + ": not a component this template can add");
    Value next = layer_->data();
    set_value_at(next, {component}, multi_row(component) ? Value::array({new_row(component)}) : Value::make_table());
    apply(std::move(next));
}

}  // namespace mc2vr::editor
