// The vehicle seats' placements, a bootstrap generator (docs/vehicle_first_person.md "Generated
// placements", docs/mod_assets.md "Bootstrap generators"), from the seat clips posed on the player
// skeleton:
//  - every car template's first-person driver seat: the palm helpers through the seat hardpoint
//    into the car model's space, the wheel fit (assets/wheel_fit.hpp) → a
//    hardpoint HP_VR_SteeringWheel on the car model and a PhysicalLink row spawning the wheel
//    template of the nearest radius on it;
//  - every first-person seat (not bIsRiderInvisible, not a helicopter's) of every vehicle model:
//    the seated pelvis → a hardpoint HP_VR_SeatHips_<seat hardpoint> under the seat hardpoint
//    (seat_hips_name), and a VrSeat row on the seat templates seated there.
// Filled into the model overrides (models/vehicles/<model>.toml) and template overrides
// (templates/vehicles/<Name>.toml), ours of that name wherever it lives, else new ones there.
// `mc2vr_packager fit-seats`.
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "assets/animation_table.hpp"
#include "assets/assets.hpp"
#include "assets/bootstrap.hpp"
#include "assets/preview.hpp"
#include "assets/names.hpp"
#include "assets/wheel_fit.hpp"

namespace mc2vr::assets::seat_fit {

// Where new model / template overrides go.
inline const char *const MODEL_DIR = "models/vehicles";
inline const char *const TEMPLATE_DIR = "templates/vehicles";
inline const char *const HARDPOINT = "HP_VR_SteeringWheel";
inline const char *const LINK_NAME = "SteeringWheel";
inline const char *const VR_SEAT = "VrSeat";
inline const char *const VR_STEERING_WHEEL = "VrSteeringWheel";
// A seat's hips hardpoint: "HP_VR_SeatHips_" + the seat hardpoint's hash as 8 upper-case hex digits.
// A naming convention of the model data, as the engine's own HP_ names are: the carrier derives the
// same name from the seat hardpoint the rider's link names (vr/seat_view.cpp), the editor's
// attachments from the seat rows (docs/vehicle_first_person.md "The view").
std::string seat_hips_name(std::uint32_t seat_hardpoint);
// The hand-made wheel base template (assets/templates/vehicle_interior/: a template from scratch,
// Name + ModelName + VrSteeringWheel). The controls to choose from are our other hand-made templates
// with a VrSteeringWheel row whose ModelName is a rigid_model with its RimHardpoint (the size
// templates "MC2VR Steering Wheel r<n>", "MC2VR Handlebars r<n>").
inline const char *const WHEEL_PARENT = "MC2VR Steering Wheel";
// Placeholder boat steering wheels copy their seat-relative wheel offset (from driver hips) and
// orientation from this car template.
inline const char *const BOAT_WHEEL_REFERENCE = "Phoenix (racing)";

// A steering control to choose from: its template, its model, the rim radius (m) = the built
// model's RimHardpoint distance from its origin (what the carrier reads), whether its ControlType
// is Handlebars.
struct WheelTemplate {
    std::string name, model;
    double radius = 0;
    bool handlebars = false;
};

struct Options {
    fs::path game_data;
    fs::path glb_dir;   // the exported .blend sources (the wheel models are built to read their HP_VR_Rim)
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
    std::vector<std::uint32_t> seat_templates;    // the driver links' child templates (the seats)
    std::uint32_t vehicle_class = 0, vehicle_name = 0;
    std::uint32_t clip = 0;
    bool bike = false;   // Motorcycle class (the wheel stands in for the handlebar)
    bool boat = false;   // ControllerBoat (placeholder wheel copied from BOAT_WHEEL_REFERENCE relative to driver hips)
    bool mid = false;    // the clip posed at its middle (a bike's analog steer clip), else frame 0
    std::array<V3, 2> palm{};   // left, right; the car model's space
    wheel_fit::Wheel<double> wheel{};   // the car model's space
    std::string skip;   // why it gets no wheel; empty = fitted
    std::string no_override;   // fitted, but its template gets no link (why)
    int stock_links = 0;   // stock PhysicalLink rows (restated)
};

// One car model's placement (from its templates' fits).
struct Placement {
    std::uint32_t model = 0;
    std::uint32_t parent = 0;   // the seat hardpoint's parent node
    V3 offset{}, rotation{};    // the hardpoint as authored (m from the parent's rest origin; XYZ Euler deg)
    wheel_fit::Wheel<double> wheel{};
    std::size_t choice = 0;   // into Result::wheels: the nearest radius (a bike: among the handlebars)
    std::uint32_t clip = 0;
    bool split = false;
    std::vector<std::size_t> seats;   // into Result::seats: the templates that use it
    std::string conflict;   // variants disagreeing with the most used one (their templates: no override)
    std::string skip;       // no override possible (why)
    std::string note;       // agreeing variants (several clips / seats)
};

// One first-person seat of a vehicle template (a SeatLink row, not bIsRiderInvisible) and its
// seated pose.
struct SeatUse {
    std::string name, seat_template_name;   // the vehicle template's Name, the seat template's
    std::uint32_t vehicle = 0, model = 0;
    std::uint32_t seat_name = 0, hardpoint = 0;   // SeatLink.NAME, .Hardpoint
    std::uint32_t seat_template = 0;              // the link's child
    std::string kind;   // "driver" / "passenger" / "gunner" (ControllerTurret) / "rider" (no controller)
    std::uint32_t clip = 0;
    bool mid = false;     // posed at the clip's middle (a bike's or boat's analog steer clip, centred)
    bool posed = false;
    V3 pelvis{};          // seat space (the effective pelvis: Bone_Hips less its reference offset, as the carrier's seated body solve takes it)
    std::string none;     // not posed (why: no VehicleAnimationSet, the default clip, no model …)
};

// One seat hardpoint's seated pelvis on a vehicle model (from its templates' clips).
struct Hips {
    std::uint32_t model = 0, seat = 0;   // the vehicle model, the seat hardpoint (the hardpoint's parent)
    std::string name;                    // HP_VR_SeatHips_<seat>
    V3 pelvis{};                         // seat space
    V3 offset{}, rotation{};             // as authored (model axes from the seat's rest origin; the seat's axes)
    std::uint32_t clip = 0;
    bool mid = false;
    std::vector<std::size_t> uses;   // into Result::uses: posed there
    std::vector<std::size_t> unposed;   // into Result::uses: seated there without a clip of their own (these hips serve them)
    std::string skip;       // no hardpoint (why)
    std::string note;       // agreeing clips
    std::string conflict;   // clips past SAME_M from the most common one (it was used)
};

// One seat template given a VrSeat row (or refused one).
struct SeatTemplate {
    std::uint32_t id = 0;
    std::string name;
    std::vector<std::size_t> hips;   // into Result::hips: the seats it sits on with hips
    std::string skip;                // no VrSeat (why)
};

struct Result {
    std::vector<WheelTemplate> wheels;   // by radius
    std::vector<Seat> seats;
    std::vector<Placement> models;
    std::vector<SeatUse> uses;
    std::vector<Hips> hips;
    std::vector<SeatTemplate> seat_templates;
    // Per seat template its VrSeat row; per car template the wheel's PhysicalLink row; per model its
    // hardpoints (the wheel, the seat hips).
    std::vector<bootstrap::Edit> edits;
    std::map<std::uint32_t, std::string> model_names;   // model -> its name (names.txt name, else hex)
    NameTable names;   // Options::names (the report names models and hardpoints)
    // What our files already hold (the hand-placement note leaves out what was placed by hand):
    // per model hash its authored node names; the templates with a VrSeat key of their own.
    std::map<std::uint32_t, std::set<std::string>> authored_nodes;
    std::set<std::string> authored_vr_seats;
    int bikes = 0;   // Motorcycle-class driver seats among the seats
    int boats = 0;   // ControllerBoat driver seats among the seats
    int helicopter_seats = 0;   // first-person-flagged seats of helicopters (third person: none derived)
    int no_model = 0, non_vehicles = 0;   // templates with seats left out: no ModelName (class bases), not vehicles
};

// What a seat's rider plays seated (shared with the editor's seated-rider preview): the idle clip
// for the vehicle's VehicleAnimationSet and the seat's SeatLink.NAME; a driver steering through
// the analog event (a Motorcycle-class vehicle's, or a seat without ControllerCar: boats …) that
// clip at its middle (centred) where it resolves. `fallback`: the default clip (no pose of its own).
struct SeatedClip {
    std::uint32_t clip = 0;
    bool mid = false;
    bool fallback = true;
};
SeatedClip seated_clip(const AnimationTable &actions, const AnimationTable &vehicles, std::uint32_t vehicle_class,
                       std::uint32_t vehicle_name, std::uint32_t seat_name, bool driver, bool car_seat);
// The seated pelvis of a posed skeleton (`posed`: pose_nodes of `skeleton`), model space: the
// carrier's effective pelvis (full_body): Bone_Hips' position less its reference offset under the
// Root, turned by the Root. AssetError if the skeleton lacks Bone_Root / Bone_Hips under it.
V3 seated_pelvis(const std::vector<PreviewNode> &skeleton, const std::vector<PreviewNode> &posed);

Result fit_seats(const Assets &assets, const Options &opt);
// The report: per model the clip, palms, fit, wheel and its templates; the seat hips; the skipped and odd cases.
std::string report(const Result &r);
// The seats needing hand placement (no derived hips: no clip, no hardpoint …, and not placed by
// hand in our files; conflicting clips) as a markdown note (docs/vehicle_seat_hips.md).
std::string hand_placement_note(const Result &r);

}  // namespace mc2vr::assets::seat_fit
