#include "editor/model/outline.hpp"

#include <cctype>
#include <functional>
#include <map>

namespace mc2vr::editor {

namespace {

std::string lower(std::string s)
{
    for (char &c : s)
        c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

}  // namespace

std::string badge_text(Origin o, const std::string &source)
{
    if (o == Origin::Stock || o == Origin::ThisLayer)
        return origin_name(o);
    std::string s = source.substr(source.rfind('/') + 1);
    if (s.size() > 5 && s.compare(s.size() - 5, 5, ".toml") == 0)
        s.resize(s.size() - 5);
    return s.empty() ? origin_name(o) : s;
}

std::string badge_tooltip(Origin o, const std::string &source)
{
    return source.empty() ? origin_name(o) : std::string(origin_name(o)) + ": " + source;
}

std::vector<OutlineEntry> outline_of(const ModelNodes &nodes)
{
    std::function<OutlineEntry(int)> entry = [&](int i) {
        const ModelNode &n = nodes.nodes[std::size_t(i)];
        OutlineEntry e;
        e.key = n.name;
        e.label = n.label;
        e.icon = n.kind == NodeKind::Bone ? "insert-link-symbolic" : "mark-location-symbolic";
        e.origin = n.origin;
        e.source = n.source;
        for (int c : n.children)
            e.children.push_back(entry(c));
        return e;
    };
    std::vector<OutlineEntry> out;
    for (int r : nodes.roots)
        out.push_back(entry(r));
    return out;
}

std::vector<OutlineEntry> outline_of(const ModelNodes &nodes, FieldType::Nodes which)
{
    if (which == FieldType::Nodes::All)
        return outline_of(nodes);
    NodeKind want = which == FieldType::Nodes::Bones ? NodeKind::Bone : NodeKind::Hardpoint;
    std::function<bool(int, OutlineEntry &)> entry = [&](int i, OutlineEntry &e) {
        const ModelNode &n = nodes.nodes[std::size_t(i)];
        e.key = n.name;
        e.label = n.label;
        e.icon = n.kind == NodeKind::Bone ? "insert-link-symbolic" : "mark-location-symbolic";
        e.origin = n.origin;
        e.source = n.source;
        for (int c : n.children) {
            OutlineEntry ce;
            if (entry(c, ce))
                e.children.push_back(std::move(ce));
        }
        return n.kind == want || !e.children.empty();
    };
    std::vector<OutlineEntry> out;
    for (int r : nodes.roots) {
        OutlineEntry e;
        if (entry(r, e))
            out.push_back(std::move(e));
    }
    return out;
}

std::vector<OutlineEntry> outline_of(const std::vector<ModelMaterial> &materials)
{
    std::vector<OutlineEntry> out;
    for (const ModelMaterial &m : materials) {
        OutlineEntry e;
        e.key = m.name;
        e.label = m.label;
        e.icon = "preferences-color-symbolic";
        e.origin = m.origin;
        e.source = m.source;
        // a material edited above stock shows where the edit is (its fields carry the rest)
        for (const Field &f : m.fields)
            if (f.origin != Origin::Stock && (e.origin == Origin::Stock || f.origin == Origin::ThisLayer)) {
                e.origin = f.origin;
                e.source = f.source;
            }
        out.push_back(std::move(e));
    }
    return out;
}

std::vector<OutlineEntry> outline_of(const std::vector<TemplateComponent> &components)
{
    std::vector<OutlineEntry> out;
    for (const TemplateComponent &c : components) {
        OutlineEntry e;
        e.key = c.path.empty() ? c.name : join_path(c.path);
        e.label = c.name;
        e.icon = c.path.empty() ? "document-properties-symbolic" : "package-x-generic-symbolic";
        e.origin = c.origin;
        e.source = c.source;
        if (c.multi_row)
            e.detail = std::to_string(c.rows.size()) + (c.rows.size() == 1 ? " row" : " rows");
        else if (c.overridden && c.origin == Origin::Stock)
            for (const Field &f : c.fields)
                if (f.origin != Origin::Stock) {
                    e.origin = f.origin;   // where the edit is
                    e.source = f.source;
                    if (f.origin == Origin::ThisLayer)
                        break;
                }
        for (const TemplateRow &r : c.rows) {
            OutlineEntry re;
            re.key = join_path(r.path);
            re.label = r.name;
            re.icon = "view-list-symbolic";
            re.origin = r.origin;
            re.source = r.source;
            e.children.push_back(std::move(re));
        }
        out.push_back(std::move(e));
    }
    return out;
}

std::vector<OutlineEntry> filter_outline(const std::vector<OutlineEntry> &entries, const std::string &filter)
{
    if (filter.empty())
        return entries;
    std::string f = lower(filter);
    std::vector<OutlineEntry> out;
    for (const OutlineEntry &e : entries) {
        std::vector<OutlineEntry> kids = filter_outline(e.children, filter);
        bool hit = lower(e.label).find(f) != std::string::npos || lower(e.key).find(f) != std::string::npos;
        if (!hit && kids.empty())
            continue;
        OutlineEntry c = e;
        c.children = hit && kids.empty() ? std::vector<OutlineEntry>{} : std::move(kids);
        out.push_back(std::move(c));
    }
    return out;
}

std::vector<std::string> outline_path(const std::vector<OutlineEntry> &entries, const std::string &key)
{
    for (const OutlineEntry &e : entries) {
        if (e.key == key)
            return {e.key};
        std::vector<std::string> p = outline_path(e.children, key);
        if (!p.empty()) {
            p.insert(p.begin(), e.key);
            return p;
        }
    }
    return {};
}

Inspected inspect(const std::vector<ModelMaterial> &materials, const std::string &key)
{
    Inspected out;
    for (const ModelMaterial &m : materials)
        if (m.name == key) {
            out.found = true;
            out.title = m.label;
            out.subtitle = "material";
            out.origin = m.origin;
            out.source = m.source;
            out.fields = m.fields;
        }
    return out;
}

Inspected inspect(const std::vector<TemplateComponent> &components, const std::string &key)
{
    Inspected out;
    for (const TemplateComponent &c : components) {
        std::string ck = c.path.empty() ? c.name : join_path(c.path);
        if (ck == key) {
            out.found = true;
            out.title = c.name;
            out.subtitle = c.path.empty() ? "file keys" :
                           c.multi_row ? std::to_string(c.rows.size()) + (c.rows.size() == 1 ? " row" : " rows") :
                                         "component";
            out.origin = c.origin;
            out.source = c.source;
            out.fields = c.fields;
            if (c.multi_row && c.editable)
                out.actions.push_back({InspectAction::Kind::AddRow, c.name});
            return out;
        }
        for (const TemplateRow &r : c.rows)
            if (join_path(r.path) == key) {
                out.found = true;
                out.title = c.name + " " + r.name;
                out.subtitle = "row " + std::to_string(r.index + 1) + " of " + std::to_string(c.rows.size()) +
                               (c.editable ? " (an edit restates every row in this file)" : "");
                out.origin = r.origin;
                out.source = r.source;
                out.fields = r.fields;
                if (c.editable) {
                    using K = InspectAction::Kind;
                    out.actions.push_back({K::MoveUp, c.name, r.index, r.index > 0});
                    out.actions.push_back({K::MoveDown, c.name, r.index, r.index + 1 < c.rows.size()});
                    out.actions.push_back({K::RemoveRow, c.name, r.index});
                    out.actions.push_back({K::AddRow, c.name});
                }
                return out;
            }
    }
    return out;
}

ActionLook action_look(InspectAction::Kind k)
{
    switch (k) {
    case InspectAction::Kind::AddRow: return {"Add row", "list-add-symbolic", "Append a row (every field zero)"};
    case InspectAction::Kind::RemoveRow: return {"Remove row", "list-remove-symbolic", "Remove this row"};
    case InspectAction::Kind::MoveUp: return {"Move up", "go-up-symbolic", "Move this row up (row order is data)"};
    case InspectAction::Kind::MoveDown: return {"Move down", "go-down-symbolic", "Move this row down (row order is data)"};
    }
    return {"", "", ""};
}

std::string run_action(Document &doc, const InspectAction &a)
{
    auto row_key = [&](std::size_t i) { return join_path({a.component, std::to_string(i)}); };
    switch (a.kind) {
    case InspectAction::Kind::AddRow: {
        std::size_t n = doc.rows(a.component).size();
        doc.add_row(a.component);
        return row_key(n);
    }
    case InspectAction::Kind::RemoveRow:
        doc.remove_row(a.component, a.row);
        return join_path({a.component});
    case InspectAction::Kind::MoveUp:
        doc.move_row(a.component, a.row, a.row - 1);
        return row_key(a.row - 1);
    case InspectAction::Kind::MoveDown:
        doc.move_row(a.component, a.row, a.row + 1);
        return row_key(a.row + 1);
    }
    return {};
}

Outline outline_of_file(const Document &doc)
{
    Outline result;
    std::vector<OutlineEntry> &out = result.value;
    if (doc.file_fields().empty())
        return result;
    OutlineEntry e;
    e.key = "(asset)";
    e.label = doc.file();
    e.icon = "text-x-generic-symbolic";
    e.origin = Origin::ThisLayer;
    e.source = doc.file();
    out.push_back(std::move(e));
    return result;
}

Inspected inspect_file(const Document &doc, const std::string &key)
{
    Inspected out;
    if (key != "(asset)")
        return out;
    out.found = true;
    out.title = doc.file();
    out.subtitle = "file keys";
    out.origin = Origin::ThisLayer;
    out.source = doc.file();
    out.fields = doc.file_fields();
    return out;
}
namespace {

// A template's document: our template asset of that Name, else the stock one
std::string template_link(const Document &doc, std::uint32_t id)
{
    std::string name = doc.project().resolved_template_name(id);
    if (name.empty())
        return {};
    if (const assets::Asset *a = doc.project().assets().find(name, "template"))
        return a->file;
    StockRef st{"template", name};
    return doc.project().override_of(st).empty() ? st.id() : doc.project().override_of(st);
}

std::string template_name(const Document &doc, std::uint32_t id)
{
    std::string name = doc.project().resolved_template_name(id);
    return name.empty() ? assets::hex8(id) : name;
}

}  // namespace

Outline outline_of_nodes(const Document &doc)
{
    const Resolved<ModelNodes> &nodes = doc.model_nodes();
    Outline out = outline_of(nodes);
    std::map<std::uint32_t, std::vector<std::string>> on;   // node hash -> the items' names
    for (const Attachment &a : doc.attachments().value)
        on[a.hardpoint].push_back(template_name(doc, a.item));
    if (on.empty())
        return out;
    std::function<void(OutlineEntry &)> mark = [&](OutlineEntry &e) {
        int i = nodes.value.find(e.key);
        if (auto it = i >= 0 ? on.find(nodes.value.nodes[std::size_t(i)].hash) : on.end(); it != on.end()) {
            e.marker = "mail-attachment-symbolic";
            e.marker_tooltip = "Attachments:";
            for (const std::string &n : it->second)
                e.marker_tooltip += " " + n + (&n == &it->second.back() ? "" : ",");
        }
        for (OutlineEntry &c : e.children)
            mark(c);
    };
    for (OutlineEntry &e : out.value)
        mark(e);
    return out;
}

std::vector<NodeAttachment> attachments_on(const Document &doc, const std::string &node)
{
    std::vector<NodeAttachment> out;
    const ModelNodes &nodes = doc.model_nodes().value;
    int i = nodes.find(node);
    if (i < 0)
        return out;
    std::uint32_t hash = nodes.nodes[std::size_t(i)].hash;
    for (const Attachment &a : doc.attachments().value) {
        if (a.hardpoint != hash)
            continue;
        NodeAttachment r;
        r.key = a.key;
        r.name = doc.project().resolved_template_name(a.item);
        r.hash = assets::hex8(a.item);
        r.link = template_link(doc, a.item);
        r.drawable = a.model != 0;
        r.shown = r.drawable && doc.attachment_shown(a.key);
        // the row: its component, its holder (a link row's parent template), in our template's file or stock
        const assets::Asset *ours = doc.project().assets().by_file(template_link(doc, a.owner));
        r.row = a.component + (a.owner != a.item ? " of " + template_name(doc, a.owner) : "") + " · " +
                (ours ? ours->file : "stock") + (r.drawable ? "" : " · no model");
        r.row_tooltip = ours ? "Our template: " + ours->file : "A stock template's row";
        out.push_back(std::move(r));
    }
    return out;
}

}  // namespace mc2vr::editor
