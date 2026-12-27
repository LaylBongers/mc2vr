#include "assets/weapon_fit.hpp"

#include <cstring>

#include "assets/templates.hpp"

namespace mc2vr::assets::weapon_fit {

namespace {

// A field of a fixed-size row as its schm offset holds it (a bitfield's bits).
std::uint32_t field_u32(const Bytes &row, const Comp::Field &f)
{
    std::uint32_t v = 0;
    if (row.size() >= f.byte() + 4)
        std::memcpy(&v, row.data() + f.byte(), 4);
    if (f.width() != 0)
        v = (v >> f.bit()) & (f.width() >= 32 ? 0xFFFFFFFFu : (1u << f.width()) - 1);
    return v;
}

// The component the generated rows are of, and its field the stock EquipmentClass decides.
constexpr const char *VR_WEAPON = "VrWeapon";
constexpr const char *ONE_HANDED = "OneHanded";

// A new VrWeapon row as an asset table: every defined field at its default (as its definition
// authors it; a bool as 0 / 1), OneHanded as given.
Value row_table(const ComponentDef &type, bool one_handed)
{
    Value t = Value::make_table();
    for (const ComponentDef::Field &f : type.fields) {
        if (f.name == ONE_HANDED)
            t.set(f.name, Value::integer(one_handed ? 1 : 0));
        else if (f.type == ComponentDef::Type::Bool || f.type == ComponentDef::Type::Enum)
            t.set(f.name, Value::integer(std::int32_t(f.default_bits())));
        else
            t.set(f.name, f.default_value);
    }
    return t;
}

}  // namespace

Result fit_weapons(const Assets &assets, const fs::path &game_data)
{
    Result r;
    const std::vector<ComponentDef> defs = component_defs(assets);
    const ComponentDef *def = find_def(defs, VR_WEAPON);
    if (!def)
        throw AssetError(std::string("fit-weapons: no component definition ") + VR_WEAPON + " (assets/components/)");
    if (def->require(ONE_HANDED).type != ComponentDef::Type::Bool)
        throw AssetError(def->file + ": " + ONE_HANDED + ": fit-weapons writes it as a bool");
    World w(stock_world(game_data), defs);
    const Comp *eq = w.comp("Equipment");
    const Comp::Field *cls = eq ? eq->field(name_hash("EquipmentClass")) : nullptr;
    const Comp::Field *type = eq ? eq->field(name_hash("Type")) : nullptr;
    if (!cls || cls->width() != 0 || !type)
        throw AssetError("fit-weapons: the stock world lacks Equipment.EquipmentClass / Equipment.Type");
    const Comp *vr_weapon = w.comp(VR_WEAPON);
    const std::uint32_t one_handed = name_hash(ONE_HANDED_CLASS);
    std::map<std::uint32_t, std::string> name_of;
    std::map<std::string, std::size_t> name_count;
    for (const auto &[n, ids] : w.names) {
        name_count[n] = ids.size();
        for (std::uint32_t id : ids)
            name_of[id] = n;
    }
    for (std::uint32_t tid : w.flgs_order) {
        const std::vector<Bytes> rows = eq->rows(tid);
        if (rows.empty() || field_u32(rows.front(), *type) != SLOT_TYPE)
            continue;
        Gun g;
        g.id = tid;
        g.name = name_of.count(tid) ? name_of[tid] : hex8(tid);
        g.one_handed = field_u32(rows.front(), *cls) == one_handed;
        if (!name_of.count(tid))
            g.skip = "no Name";
        else if (name_count[g.name] > 1)
            g.skip = "its Name is shared by several stock templates";
        else if (vr_weapon && !vr_weapon->rows(tid).empty())
            g.skip = "the stock template has a VrWeapon row";
        if (g.skip.empty()) {
            bootstrap::Edit e;
            e.file = bootstrap::file_for(assets, g.name, "template", TEMPLATE_DIR);
            e.header = Value::make_table({{"inherits", Value::string(g.name)}, {"kind", Value::string("template")}});
            e.keys = Value::make_table({{VR_WEAPON, row_table(*def, g.one_handed)}});
            r.edits.push_back(std::move(e));
        }
        r.guns.push_back(std::move(g));
    }
    return r;
}

std::string report(const Result &r)
{
    std::string out;
    int written = 0, one = 0, one_written = 0;
    for (const Gun &g : r.guns) {
        out += hex8(g.id) + "  " + g.name + (g.one_handed ? "  (one-handed)" : "") +
               (g.skip.empty() ? "" : "  SKIPPED: " + g.skip) + "\n";
        written += g.skip.empty();
        one += g.one_handed;
        one_written += g.one_handed && g.skip.empty();
    }
    out += std::to_string(r.guns.size()) + " templates of Equipment Type " + std::to_string(SLOT_TYPE) + " (" +
           std::to_string(one) + " of EquipmentClass \"" + ONE_HANDED_CLASS + "\"), " + std::to_string(written) +
           " given a [VrWeapon] row (" + std::to_string(one_written) + " OneHanded = 1, " +
           std::to_string(written - one_written) + " the defined defaults)\n";
    return out;
}

}  // namespace mc2vr::assets::weapon_fit
