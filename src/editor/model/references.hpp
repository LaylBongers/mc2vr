// Which values reference what (docs/editor.md "References"): one declarative table, (asset kind,
// component, field) -> what the value is (a reference's target and storage, a name, or the plain
// type a field-name rule gives). Read by the field typing (Document::type_field) and by the
// annotation of values (Document::annotate: a hash's or id's name and link). The first matching
// rule wins.
#pragma once

#include <string>
#include <vector>

#include "editor/model/project.hpp"

namespace mc2vr::editor {

struct ReferenceRule {
    const char *kind;        // the asset kind (a glob; content keys: the resolved asset's, a fragment's host's)
    const char *component;   // the key path's first segment (a glob); "" = a top-level key of the file
                             // (its meta keys, matched with the file's own kind)
    const char *field;       // the key (a glob: `*` any run of characters)
    ValueType type;          // Reference, References, Name; or the plain type of a field-name rule (Text, ...)
    FieldType::Target target = FieldType::Target::Asset;
    FieldType::Storage storage = FieldType::Storage::Hash;
    std::vector<std::string> kinds = {};   // Asset: the kinds offered; "{kind}" = the file's own kind
    FieldType::Nodes nodes = FieldType::Nodes::All;   // Node: which the picker shows
    FieldType::Hosts hosts = FieldType::Hosts::Own;   // Node: whose nodes
    bool clearable = false;  // may be None (0 / empty)
    bool ordered = false;    // References: the order means something
    const char *category = "";   // Asset (templates): the template category offered ("" = any)
};

const std::vector<ReferenceRule> &reference_rules();
// The first rule for a key path of an asset kind, or null.
const ReferenceRule *reference_rule(const std::string &kind, const KeyPath &path);
// The field type a rule gives: `own` the file's kind ("{kind}"), `model` the model edited (a
// Node reference on the edited model's nodes).
FieldType field_type(const ReferenceRule &rule, const std::string &own, const std::string &model);
// `*` matches any run of characters, the rest itself.
bool glob_match(const char *pattern, const std::string &s);

}  // namespace mc2vr::editor
