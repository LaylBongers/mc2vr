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
    std::string marker;           // a dim symbolic icon after the label ("" = none; nodes: items dock on it)
    std::string marker_tooltip;   // what it marks ("Attachments: Grenade, C4")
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

// A structure edit an inspector offers on its item (a multi-row component's rows): the widget
// shows it as a button and runs it (run_action).
struct InspectAction {
    enum class Kind { AddRow, RemoveRow, MoveUp, MoveDown } kind;
    std::string component;
    std::size_t row = 0;    // RemoveRow / MoveUp / MoveDown: the row
    bool enabled = true;
};
// What an inspector shows of a selected item.
struct Inspected {
    bool found = false;
    std::string title;      // "DefaultLib.hair (1234ABCD)", "SeatLink [0]"
    std::string subtitle;   // "material", "component", "row of SeatLink (rows are set whole: read-only here)"
    Origin origin = Origin::Stock;
    std::string source;
    std::vector<Field> fields;
    std::vector<InspectAction> actions;
};
// The label, icon and tooltip of an action.
struct ActionLook {
    const char *label, *icon, *tooltip;
};
ActionLook action_look(InspectAction::Kind k);
// Runs the action on the document; returns the key of the item to inspect next (the moved row, the
// new row, the component of a removed row).
std::string run_action(Document &doc, const InspectAction &a);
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
// The node tree (outline_of(doc.model_nodes())) with a marker on each node items dock on
// (Document::attachments).
Outline outline_of_nodes(const Document &doc);
// An item that docks on a node (Document::attachments), as the node inspector lists it.
struct NodeAttachment {
    std::string key;           // Attachment::key (Document::show_attachment)
    std::string name, hash;    // the item template's Name ("" = unknown) and id (8 hex digits)
    std::string link;          // the item template's document ("" = none)
    std::string row;           // the row it comes from: "EquipmentDock · stock", "PhysicalLink of X · templates/X.toml"
    std::string row_tooltip;   // whose row it is: ours (the file) or stock
    bool drawable = false;     // it has a model (it can be shown)
    bool shown = false;
};
// The items that dock on the node of that name, in the world's row order.
std::vector<NodeAttachment> attachments_on(const Document &doc, const std::string &node);

}  // namespace mc2vr::editor
