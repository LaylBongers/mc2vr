// The first-person driver seats' generated placements (docs/vehicle_first_person.md "Generated
// placements"): every car template's first-person driver seat, its seated clip posed on the player
// skeleton. The palm helpers through the seat hardpoint into the car model's space, the carrier's
// own fit (common/steering_wheel_fit.hpp) → a hardpoint HP_VR_SteeringWheel on the car model and a
// PhysicalLink row spawning the wheel model of the fitted radius on it; the seated pelvis → a
// hardpoint HP_VR_SeatHips_<seat hardpoint hash> under the seat hardpoint (the seat view's eye
// anchor). The generated asset files live in assets/models/vehicles/ and
// assets/templates/vehicles/ (docs/mod_assets.md "Generated files"). `mc2vr_packager fit-seats`.
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "assets/assets.hpp"
#include "assets/names.hpp"
#include "common/steering_wheel_fit.hpp"

namespace mc2vr::assets::seat_fit {

// The generated-only folders (every generated file lives in one, nothing else does): the car
// model overrides, the car template overrides and the wheel templates.
inline const char *const MODEL_DIR = "models/vehicles";
inline const char *const TEMPLATE_DIR = "templates/vehicles";
// Whether an asset file ("models/vehicles/<name>.toml") is a generated one (directly in one of them).
bool generated(const std::string &file);
inline const char *const HARDPOINT = "HP_VR_SteeringWheel";
inline const char *const LINK_NAME = "SteeringWheel";
// The seated pelvis's hardpoint of the seat on hardpoint `seat`: "HP_VR_SeatHips_<8 hex digits, upper
// case>" (the carrier hashes the same text from the rider link's hardpoint hash).
std::string hips_hardpoint(std::uint32_t seat);
// "Action Hijack Prop (Pistol)": ModelName + Name only, made to ride a hardpoint (the wheel
// templates derive from it); the derived ids: WHEEL_ID_BASE + (radius cm - kMinCm).
inline const char *const WHEEL_PARENT = "Action Hijack Prop (Pistol)";
inline const std::uint32_t WHEEL_ID_BASE = 0x8000F000;
// Derived ids from here up are free for hand-made templates (the editor's New asset starts here).
inline const std::uint32_t FIRST_FREE_ID = 0x8000F010;
std::string wheel_template(int cm);   // "MC2VR Steering Wheel r<cm>"
std::string wheel_model(int cm);      // "mc2vr_steering_wheel_r<cm>"

struct Options {
    fs::path game_data;
    double tilt_deg = wheel_fit::kDefaultTiltDeg;
    std::string skeleton = "pmc_hum_mattias";   // the player model the clips are posed on
    std::map<std::uint32_t, std::string> field_names;   // the exe's strings: restated rows' field names
    NameTable names;   // the car models' names: a known one names the model override's file (else its hash)
};

using V3 = std::array<double, 3>;

// One car template's first-person driver seat and its fit.
struct Seat {
    std::string name;   // the template's Name
    std::uint32_t id = 0, model = 0;
    std::uint32_t seat_name = 0, hardpoint = 0;   // SeatLink.NAME, .Hardpoint
    std::uint32_t vehicle_class = 0, vehicle_name = 0;
    std::uint32_t clip = 0;
    bool bike = false;   // Motorcycle class (the wheel stands in for the handlebar)
    bool mid = false;    // the clip posed at its middle (a bike's analog steer clip), else frame 0
    std::array<V3, 2> palm{};   // left, right; the car model's space
    bool has_pelvis = false;
    V3 pelvis{};   // the seated pelvis in seat space (the carrier's effective pelvis: Bone_Hips less its reference offset)
    wheel_fit::Wheel<double> wheel{};   // the car model's space
    std::string skip;   // why it gets no wheel; empty = fitted
    std::string no_override;   // fitted, but its template can't be overridden (why)
    int stock_links = 0;   // stock PhysicalLink rows (restated)
};

// One car model's placement (from its templates' fits).
struct Placement {
    std::uint32_t model = 0;
    std::uint32_t parent = 0;   // the seat hardpoint's parent node
    V3 offset{}, rotation{};    // the hardpoint as authored (m from the parent's rest origin; XYZ Euler deg)
    wheel_fit::Wheel<double> wheel{};
    int cm = 0;
    std::uint32_t clip = 0;
    bool split = false;
    std::vector<std::size_t> seats;   // into Result::seats: the templates that use it
    std::string conflict;   // variants disagreeing with the most used one (their templates: no override)
    std::string skip;       // no override possible (why)
    std::string note;       // agreeing variants (several clips / seats)
};

// One seat hardpoint's seated pelvis on a car model (from its templates' clips).
struct Hips {
    std::uint32_t model = 0, seat = 0;   // the car model, the seat hardpoint (the hardpoint's parent)
    V3 pelvis{};                         // seat space
    V3 offset{}, rotation{};             // as authored (model axes from the seat's rest origin; the seat's axes)
    std::uint32_t clip = 0;
    bool mid = false;
    std::vector<std::size_t> seats;   // into Result::seats
    std::string skip;   // no hardpoint (why: a disagreeing clip, a default-clip template, a hand-made model)
    std::string note;   // agreeing clips
};

struct Result {
    std::vector<Seat> seats;
    std::vector<Placement> models;
    std::vector<Hips> hips;
    std::map<std::string, Value> files;   // "models/vehicles/<name>.toml", "templates/vehicles/…" -> its content
    int bikes = 0;   // Motorcycle-class driver seats among the seats
};

Result fit_seats(const Assets &assets, const Options &opt);
// The report: per model the clip, palms, fit, variant and its templates; the seat hips; the skipped and odd cases.
std::string report(const Result &r);
// Replaces the generated folders' .toml files with the result's files (a file already identical is left alone);
// returns the lines "wrote …" / "removed …" / "unchanged: n".
std::vector<std::string> write(const fs::path &assets_dir, const Result &r);

}  // namespace mc2vr::assets::seat_fit
