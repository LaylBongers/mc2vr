#include "assets/package.hpp"

#include <fstream>
#include <iterator>
#include <regex>
#include <set>

#include "assets/models.hpp"
#include "assets/scripts.hpp"
#include "assets/templates.hpp"
#include "assets/wad.hpp"

namespace mc2vr::assets {

namespace {

Bytes read_file(const fs::path &p)
{
    std::ifstream in(p, std::ios::binary);
    if (!in)
        throw Error("cannot read " + p.string());
    return Bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

}  // namespace

std::string BuildOutput::summary(const std::string &out_path, const std::string &model_dir) const
{
    return "wrote " + out_path + " (" + std::to_string(wad.size()) + " B, " + std::to_string(models) + " models, " +
           std::to_string(scripts) + " scripts, " + std::to_string(overrides) + " overridden stock models, " +
           (world ? "a patched world" : "no world") + "; per-model files in " + model_dir + ")";
}

BuildOutput build_package(const Assets &man, const BuildOptions &opt)
{
    BuildOutput out;
    man.check_fragments(opt.game_data);
    std::vector<BlockFile> files;
    std::vector<WadAsset> wassets;
    for (const RigidModelSpec &spec : man.models(opt.glb_dir, opt.game_data)) {
        Model m = build_model(spec.name, spec.mesh, spec.material);
        Bytes data = m.serialize();
        std::uint32_t h = hash_of(spec.name);
        out.files.emplace_back(spec.name + ".model", data);
        files.push_back({h, TYPE_MODEL, std::move(data)});
        wassets.push_back({h, {0xFFFF, 0xFFFF, 0xFFFF, 0}, ASSET_CLASS_MODEL});
    }
    out.models = int(files.size());
    for (const auto &[name, src] : man.scripts()) {
        fs::path chunk = opt.script_dir / (name + ".luac");
        if (!fs::is_regular_file(chunk))
            throw AssetError(chunk.string() + " missing: compile the script first (cmake --build build/win32 --target mc2vr_wad)");
        std::uint32_t h = name_hash(name);   // the module name, hashed as the engine hashes an import (hex digits too)
        files.push_back({h, TYPE_SCRIPT, script_file(name, read_file(chunk))});
        wassets.push_back({h, {0xFFFF, 0xFFFF, 0xFFFF, 0}, ASSET_CLASS_SCRIPT});
    }
    out.scripts = int(files.size()) - out.models;
    std::vector<WadBlock> blocks;
    blocks.push_back({man.block(), 0, std::move(files)});
    // Overridden stock models: each in a block of its own, Q3 only, as the stock player models.
    std::vector<const Asset *> overrides = man.overrides(), templates = man.templates();
    if ((!overrides.empty() || !templates.empty()) && !opt.game_data) {
        out.messages.push_back(std::to_string(overrides.size()) + " overridden stock model(s) and " +
                               std::to_string(templates.size()) +
                               " template(s) skipped (no --game-data; CMake: -DMC2VR_GAME_DATA=<GAME_DIR>/data, docs/mod_assets.md)");
        overrides.clear();
        templates.clear();
    }
    ModelSchema schema(opt.game_data);
    for (const Asset *o : overrides) {
        ModelOverride built = build_override(*o, schema, man);
        out.files.emplace_back(o->name + ".model", built.data);
        std::uint32_t h = hash_of(o->name);   // a stock model named by its hash (8 hex digits) is that hash
        WadAsset entry{h, {0xFFFF, 0xFFFF, 0xFFFF, std::uint16_t(blocks.size())}, ASSET_CLASS_MODEL};
        blocks.push_back({man.override_block(o->name), 0, {{h, TYPE_MODEL, std::move(built.data)}}});
        // a split model: a block of ours per higher-quality slot the stock model fills, holding a copy
        // of the stock file of that quality (docs/reverse_engineering/model_hier.md)
        for (int q = 2; q >= 0; q--)
            if (auto &f = built.split[std::size_t(q)]) {
                entry.q[std::size_t(q)] = std::uint16_t(blocks.size());
                blocks.push_back({man.override_block(o->name, q), std::uint32_t(3 - q), {{h, TYPE_MODEL, std::move(*f)}}});
            }
        wassets.push_back(entry);
    }
    out.overrides = int(overrides.size());
    // The template database: the stock `world` with the template assets written, overriding the
    // stock one whole (its own block, Q3 only, class 17 as stock).
    if (!templates.empty()) {
        Bytes world = build_world(stock_world(*opt.game_data), templates, man);
        out.files.emplace_back("world.tdb", world);
        wassets.push_back({WORLD, {0xFFFF, 0xFFFF, 0xFFFF, std::uint16_t(blocks.size())}, ASSET_CLASS_TDB});
        blocks.push_back({man.override_block("world"), 0, {{WORLD, TYPE_TDB, std::move(world)}}});
        out.world = true;
    }
    std::set<std::pair<std::uint32_t, std::uint32_t>> keys;
    for (const WadAsset &a : wassets)
        if (!keys.insert({a.name, a.cls}).second)
            throw AssetError("two assets of one type share a name hash (" + hex8(a.name) + ")");
    out.wad = wad_write(blocks, wassets);
    return out;
}

std::map<std::uint32_t, std::string> exe_names(const fs::path &exe)
{
    std::map<std::uint32_t, std::string> names;
    std::error_code ec;
    if (!fs::is_regular_file(exe, ec))
        return names;
    Bytes data = read_file(exe);
    // re.finditer(rb"[\x20-\x7e]{2,80}"): runs of printable ASCII, split every 80 characters
    std::size_t i = 0;
    while (i < data.size()) {
        if (data[i] < 0x20 || data[i] > 0x7e) {
            i++;
            continue;
        }
        std::size_t j = i;
        while (j < data.size() && j - i < 80 && data[j] >= 0x20 && data[j] <= 0x7e)
            j++;
        if (j - i >= 2) {
            std::string s(data.begin() + std::ptrdiff_t(i), data.begin() + std::ptrdiff_t(j));
            names.emplace(name_hash(s), s);   // the first occurrence wins
            i = j;
        } else {
            i = j;
        }
    }
    return names;
}

std::vector<std::string> verify_wad(const std::string &path, const std::map<std::uint32_t, std::string> &names, bool quiet)
{
    std::vector<std::string> out;
    WadReader w(path);
    std::string chunks;
    for (std::size_t i = 0; i < w.chunks().size(); i++) {
        const auto &c = w.chunks()[i];
        chunks += (i ? ", " : "") + c.tag + " " + std::to_string(c.a) + " / " + std::to_string(c.b);
    }
    out.push_back(path + ": chunks " + chunks);
    out.push_back(std::string("  salts ") + (w.salts() == TYPE_SALTS ? "= stock" : "DIFFER from stock") + ", PTHS trailer " +
                  (w.trailer() == PTHS_TRAILER ? "= stock" : "DIFFERS from stock (" + std::to_string(w.trailer().size()) + " B)"));
    std::size_t max_files = 0;
    std::map<std::size_t, std::vector<BlockFile>> blocks;
    std::regex prx("_P(\\d+)_Q");
    for (std::size_t i = 0; i < w.index().size(); i++) {
        auto [w0, w1, w2] = w.index()[i];
        Bytes data = w.block(i);
        std::vector<BlockFile> files = block_files(data);
        max_files = std::max(max_files, files.size());
        std::uint64_t pages = 0;
        for (const BlockFile &f : files)
            if (f.type == TYPE_MODEL)
                pages += (f.data.size() + 4095) / 4096;
        if ((w1 & 0xFFFFFF) != (data.size() + SECTOR - 1) / SECTOR)
            throw FormatError("INDX unpacked size (block " + std::to_string(i) + ")");
        std::smatch m;
        if (!std::regex_search(w.paths()[i], m, prx))
            throw FormatError("block path without _P<n>_Q: " + w.paths()[i]);
        if (((w1 >> 24) & 0xF) != std::stoul(m[1]))
            throw FormatError("INDX P index (block " + std::to_string(i) + ")");
        char line[512];
        std::snprintf(line, sizeof line, "  block %zu %s: sector %#x x%u, %zu files, %zu B unpacked, pages %u (models %llu)", i,
                      w.paths()[i].c_str(), w0, w2 & 0xFFFF, files.size(), data.size(), (w2 >> 16) & 0x7FFF,
                      (unsigned long long)pages);
        out.push_back(line);
        for (const BlockFile &f : files) {
            if (f.data.size() >= 4 && std::memcmp(f.data.data(), "UCFX", 4) == 0)
                ucfx_read(f.data);   // checks the tree and the CSUM
            if (f.type == TYPE_MODEL) {
                Model mdl = Model::read(f.data);
                if (mdl.serialize() != f.data)
                    throw FormatError("model re-serialization differs: " + hex8(f.name));
                auto it = names.find(f.name);
                if (it != names.end() && !quiet)
                    out.push_back("    " + hex8(f.name) + " " + it->second + ": " + std::to_string(f.data.size()) + " B, " +
                                  check_geometry(mdl).str());
            }
        }
        blocks[i] = std::move(files);
    }
    if (w.chunk("CSUM").b < max_files)
        throw FormatError("CSUM count < the most files in one block");
    for (const WadAsset &a : w.assets())
        for (std::size_t q = 0; q < 4; q++) {
            if (q < 3 && a.q[q] == 0xFFFF)
                continue;
            auto it = blocks.find(a.q[q]);
            bool ok = it != blocks.end() &&
                      std::any_of(it->second.begin(), it->second.end(), [&](const BlockFile &f) { return f.name == a.name; });
            if (!ok)
                throw FormatError("ASET " + hex8(a.name) + " Q" + std::to_string(q) + " not in block " + std::to_string(a.q[q]));
        }
    out.push_back("  ASET " + std::to_string(w.assets().size()) + " entries, every filled slot resolves to its block");
    return out;
}

}  // namespace mc2vr::assets
