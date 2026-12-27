// The `model` kind: stock models overridden in place, resolved by the inheritance rule and
// re-serialized under their stock name (docs/mod_assets.md "model"). The stock bytes
// come through byte-identical except the fields a layer above stock sets.
#pragma once

#include <array>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

#include "assets/assets.hpp"
#include "assets/inherit.hpp"
#include "assets/model.hpp"
#include "assets/wad.hpp"

namespace mc2vr::assets {

struct ModelError : Error {
    using Error::Error;
};

class ModelSchema : public Schema {
public:
    // `game_data`: <GAME_DIR>/data (none: no stock parents, enough to validate fragments).
    // `names`: name hash -> string, for the dumps (exe_names).
    explicit ModelSchema(std::optional<fs::path> game_data, std::map<std::uint32_t, std::string> names = {})
        : game_data_(std::move(game_data)), names_(std::move(names)) {}
    std::string kind() const override { return "model"; }
    std::vector<std::string> meta() const override { return {"wad"}; }
    std::pair<Key, std::string> canon(const Path &path, const std::string &key, const Value *value) const override;
    std::optional<std::string> removable(const Path &) const override
    {
        return "removing a model's materials or nodes (or their fields) isn't built (index remapping)";
    }
    Table stock(const std::string &name, const Asset &asset) const override;

    // The wad the stock model is read from (`wad`, default vz.wad).
    static std::string wad(const Asset &asset);
    struct Stock {
        std::shared_ptr<WadReader> wad;
        Bytes data;                                  // the Q3 base file
        std::array<std::uint16_t, 4> slots{};        // its ASET entry's Q0..Q3 block indices (0xFFFF: none)
        std::array<std::optional<Bytes>, 3> split;   // [q]: the GEOM-only Q<q> file of a split model
    };
    // The stock model `name`, read through ASET as the engine finds it, with the files of its
    // higher-quality slots (cached).
    const Stock &stock_model(const std::string &name, const Asset &asset) const;

private:
    std::optional<fs::path> game_data_;
    std::map<std::uint32_t, std::string> names_;
    mutable std::map<std::pair<std::string, std::string>, Stock> cache_;
    mutable std::map<std::string, std::shared_ptr<WadReader>> wads_;
};

// A stock Model of a wad: its name hash and, where the data names it, its name ("" = unknown).
struct StockModel {
    std::uint32_t hash = 0;
    std::string name;
};
// Every Model of the wad (ASET class 19), in ASET order. Named from the world instance files
// (ASET class 9, type E6B81A54), whose placed instances carry `_<model name> 0x<id>` strings:
// about a third of vz.wad's Models (docs/reverse_engineering/asset_names.md).
std::vector<StockModel> stock_models(const WadReader &wad);

// A model asset built (an in-place override of the stock model of its name): the stock base file,
// ours, and for each higher-quality slot the stock model fills, a byte copy of the stock file of that
// quality (a split model: docs/reverse_engineering/model_hier.md "Overriding a split model").
struct ModelOverride {
    Bytes stock, data;
    std::array<std::optional<Bytes>, 3> split;   // [q]: the Q<q> file, unset where the stock slot is empty
};
ModelOverride build_override(const Asset &a, const ModelSchema &schema, const Assets &assets);

}  // namespace mc2vr::assets
