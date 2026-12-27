#include "editor/model/references.hpp"

namespace mc2vr::editor {

namespace {

using Target = FieldType::Target;
using Storage = FieldType::Storage;
using Nodes = FieldType::Nodes;
using Hosts = FieldType::Hosts;
constexpr ValueType REF = ValueType::Reference, REFS = ValueType::References, NAME = ValueType::Name;

// A template field holding a template id.
ReferenceRule template_id(const char *field)
{
    return {.kind = "template", .component = "*", .field = field, .type = REF, .storage = Storage::TemplateId,
            .kinds = {"template"}, .clearable = true};
}

// A template field holding a node hash of a model it doesn't name (the picker offers one).
ReferenceRule template_node(const char *field, Nodes nodes, Hosts hosts)
{
    return {.kind = "template", .component = "*", .field = field, .type = REF, .target = Target::Node,
            .nodes = nodes, .hosts = hosts, .clearable = true};
}

}  // namespace

const std::vector<ReferenceRule> &reference_rules()
{
    static const std::vector<ReferenceRule> rules = {
        // the file's own keys (every kind; which a file offers: Document::file_fields)
        {.kind = "*", .component = "", .field = "kind", .type = ValueType::String},
        {.kind = "*", .component = "", .field = "inherits", .type = REF, .storage = Storage::AssetName, .kinds = {"{kind}"}},
        {.kind = "*", .component = "", .field = "include", .type = REFS, .storage = Storage::FragmentPath,
         .kinds = {"{kind}_fragment"}, .ordered = true},
        {.kind = "*", .component = "", .field = "remove", .type = REFS, .target = Target::Component,
         .storage = Storage::ComponentName},
        {.kind = "*", .component = "", .field = "id", .type = NAME},
        {.kind = "*", .component = "", .field = "wad", .type = ValueType::Choice},   // the game data's .wad files
        // models, rigid models
        {.kind = "*model", .component = "nodes", .field = "parent", .type = REF, .target = Target::Node,
         .hosts = Hosts::Edited},
        {.kind = "*model", .component = "materials", .field = "shader", .type = NAME},
        {.kind = "*model", .component = "materials", .field = "surface", .type = NAME},
        // templates: TDB u32 fields (schm type 6)
        {.kind = "template", .component = "ModelName", .field = "Model", .type = REF, .kinds = {"model", "rigid_model"},
         .clearable = true},
        {.kind = "template", .component = "*", .field = "*Color*", .type = ValueType::Text},   // ARGB: hex digits
        {.kind = "template", .component = "*", .field = "*Cube*", .type = ValueType::Text},
        template_id("*Template"),
        template_id("*Guid"),
        template_id("*TemplateId"),
        template_id("child"),   // a link component's child template (assets::LINK_CHILD_NAME)
        template_node("*Remote*Hardpoint*", Nodes::Hardpoints, Hosts::Wearer),   // on the wearer: ours first
        template_node("*Remote*HardPoint*", Nodes::Hardpoints, Hosts::Wearer),
        template_node("*Hardpoint*", Nodes::Hardpoints, Hosts::Own),
        template_node("*HardPoint*", Nodes::Hardpoints, Hosts::Own),
        template_node("*Bone*", Nodes::Bones, Hosts::Own),
        // any other u32: a name hash; a value that is a stock template id links to it
        {.kind = "template", .component = "*", .field = "*", .type = NAME, .storage = Storage::TemplateId,
         .kinds = {"template"}, .clearable = true},
    };
    return rules;
}

bool glob_match(const char *p, const std::string &s)
{
    // iterative glob with backtracking to the last `*`
    std::size_t i = 0, star = std::string::npos, mark = 0;
    std::size_t n = std::char_traits<char>::length(p);
    std::size_t k = 0;
    while (i < s.size()) {
        if (k < n && p[k] == '*') {
            star = k++;
            mark = i;
        } else if (k < n && p[k] == s[i]) {
            k++;
            i++;
        } else if (star != std::string::npos) {
            k = star + 1;
            i = ++mark;
        } else {
            return false;
        }
    }
    while (k < n && p[k] == '*')
        k++;
    return k == n;
}

const ReferenceRule *reference_rule(const std::string &kind, const KeyPath &path)
{
    if (path.empty())
        return nullptr;
    bool top = path.size() == 1;
    for (const ReferenceRule &r : reference_rules()) {
        if (top != (*r.component == '\0'))
            continue;
        if (glob_match(r.kind, kind) && (top || glob_match(r.component, path.front())) && glob_match(r.field, path.back()))
            return &r;
    }
    return nullptr;
}

FieldType field_type(const ReferenceRule &r, const std::string &own, const std::string &model)
{
    FieldType t;
    t.type = r.type;
    t.ref = r.target;
    t.storage = r.storage;
    for (const std::string &k : r.kinds)
        t.kinds.push_back(k.rfind("{kind}", 0) == 0 ? own + k.substr(6) : k);
    t.nodes = r.nodes;
    t.hosts = r.hosts;
    if (r.target == Target::Node && r.hosts == Hosts::Edited)
        t.model = model;
    t.clearable = r.clearable;
    t.ordered = r.ordered;
    t.category = r.category;
    return t;
}

}  // namespace mc2vr::editor
