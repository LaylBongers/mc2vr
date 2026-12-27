// The guns' VrWeapon rows, a bootstrap generator (docs/weapons.md "Two-handed grip", docs/mod_assets.md
// "Bootstrap generators"): a full [VrWeapon] row on every stock template the VR slots handle (Equipment
// Type 0, the carrier's slot-gun rule), filled into each one's template override (ours of that Name, else
// a new one in assets/templates/weapons/):
// the declared defaults (two-handed, the default barrel segment), with OneHanded = 1 where the
// Equipment EquipmentClass is the word "Pistol" (the pistols, machine pistols, flare and laser
// designators). `mc2vr_packager fit-weapons`.
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "assets/assets.hpp"
#include "assets/bootstrap.hpp"

namespace mc2vr::assets::weapon_fit {

// Where a new template override goes.
inline const char *const TEMPLATE_DIR = "templates/weapons";
// The EquipmentClass word of the one-handed guns (hashed: the field holds its name_hash).
inline const char *const ONE_HANDED_CLASS = "pistol";
// The Equipment Type of the guns the VR slots handle (the engine's primaries; 1 = the explosives).
inline constexpr std::uint32_t SLOT_TYPE = 0;

struct Gun {
    std::uint32_t id = 0;
    std::string name;
    bool one_handed = false;
    std::string skip;   // no row (why); empty = filled in
};

struct Result {
    std::vector<Gun> guns;   // the Equipment Type 0 templates, in flgs order
    std::vector<bootstrap::Edit> edits;   // per gun its template's file and VrWeapon row
};

Result fit_weapons(const Assets &assets, const fs::path &game_data);
std::string report(const Result &r);

}  // namespace mc2vr::assets::weapon_fit
