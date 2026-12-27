// The editor's outlines and inspectors as data (docs/editor.md "Domain views"): what an outline
// (the node tree, the material list, the component list) and an inspector show of a domain view,
// GTK-free. The widgets (app/outline, app/field_inspector) only lay it out.
#pragma once

#include <string>
#include <vector>

#include "editor/model/project.hpp"

namespace mc2vr::editor {

// The short provenance badge: "stock", "this file", or the fragment's / parent's file stem
// ("player_gear"); badge_tooltip: "parent: rigs/player_gear.toml" (the full source).
std::string badge_text(Origin o, const std::string &source);
std::string badge_tooltip(Origin o, const std::string &source);

// One row of an outline: a stable key (the selection), what it shows, its children.
struct OutlineEntry {
    std::string key;     // nodes: the node's name; materials: the name; components: the dotted key path
    std::string label;   // "Bone_Hips (24C5009C)", "SeatLink [rows]"
    std::string detail;  // a dim note after the label ("bone", "3 rows")
    std::string icon;    // a symbolic icon name ("" = none)
    Origin origin = Origin::Stock;
    std::string source;
    std::vector<OutlineEntry> children;
};

// The node hierarchy (bones and hardpoints, parent -> children).
std::vector<OutlineEntry> outline_of(const ModelNodes &nodes);
// Only the bones or the hardpoints (with the ancestors leading to them).
std::vector<OutlineEntry> outline_of(const ModelNodes &nodes, FieldType::Nodes which);
std::vector<OutlineEntry> outline_of(const std::vector<ModelMaterial> &materials);
// Components; a multi-row component's rows as its children.
std::vector<OutlineEntry> outline_of(const std::vector<TemplateComponent> &components);
// What an outline lists: the entries, and why there are none (the view's error).
using Outline = Resolved<std::vector<OutlineEntry>>;
template <class T>
Outline outline_of(const Resolved<T> &view)
{
    return {outline_of(view.value), view.error};
}
inline Outline outline_of(const Resolved<ModelNodes> &nodes, FieldType::Nodes which)
{
    return {outline_of(nodes.value, which), nodes.error};
}

// The entries whose label or key holds the text (case-insensitive), with their ancestors; all for
// an empty filter.
std::vector<OutlineEntry> filter_outline(const std::vector<OutlineEntry> &entries, const std::string &filter);
// The keys from a root to the entry (its ancestors, then itself); empty if absent.
std::vector<std::string> outline_path(const std::vector<OutlineEntry> &entries, const std::string &key);

// What an inspector shows of a selected item.
struct Inspected {
    bool found = false;
    std::string title;      // "DefaultLib.hair (1234ABCD)", "SeatLink [0]"
    std::string subtitle;   // "material", "component", "row of SeatLink (rows are set whole: read-only here)"
    Origin origin = Origin::Stock;
    std::string source;
    std::vector<Field> fields;
};
Inspected inspect(const std::vector<ModelMaterial> &materials, const std::string &key);
Inspected inspect(const std::vector<TemplateComponent> &components, const std::string &key);
template <class T>
Inspected inspect(const Resolved<T> &view, const std::string &key)
{
    return inspect(view.value, key);
}
// The file's own keys (Document::file_fields) as one outline entry (key "(asset)", labelled with
// the file) and its inspector (every editor's File tab).
Outline outline_of_file(const Document &doc);
Inspected inspect_file(const Document &doc, const std::string &key);

}  // namespace mc2vr::editor
