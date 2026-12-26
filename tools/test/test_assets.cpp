// Native unit tests of the asset library (src/assets, docs/asset_library.md): the pieces that need
// no game data. The byte-exact comparison against the Python reference with game data is
// tools/test/assets_compare.sh. Build + run (the library's standalone project):
//   cmake -S src/assets -B build/host && cmake --build build/host && build/host/bin/mc2vr_assets_test
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>

#include "assets/assets.hpp"
#include "assets/inherit.hpp"
#include "assets/model.hpp"
#include "assets/package.hpp"
#include "assets/pynum.hpp"
#include "assets/rigid.hpp"
#include "assets/scripts.hpp"
#include "assets/templates.hpp"
#include "assets/ucfx.hpp"
#include "assets/wad.hpp"

using namespace mc2vr::assets;
namespace fs = std::filesystem;

static int g_fail = 0, g_checks = 0;
#define CHECK(cond, ...)                                     \
    do {                                                     \
        g_checks++;                                          \
        if (!(cond)) {                                       \
            g_fail++;                                        \
            std::printf("FAIL %s:%d %s: ", __FILE__, __LINE__, #cond); \
            std::printf(__VA_ARGS__);                        \
            std::printf("\n");                               \
        }                                                    \
    } while (0)

static bool throws(const std::function<void()> &f, const std::string &needle = {})
{
    try {
        f();
    } catch (const std::exception &e) {
        if (needle.empty() || std::string(e.what()).find(needle) != std::string::npos)
            return true;
        std::printf("  (threw, but without %s: %s)\n", needle.c_str(), e.what());
        return false;
    }
    return false;
}

static fs::path temp_dir(const std::string &name)
{
    fs::path p = fs::temp_directory_path() / ("mc2vr_assets_test_" + name);
    fs::remove_all(p);
    fs::create_directories(p);
    return p;
}

static void write(const fs::path &p, const std::string &text)
{
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}

static void write(const fs::path &p, const Bytes &b)
{
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary).write(reinterpret_cast<const char *>(b.data()), std::streamsize(b.size()));
}

// ---------------------------------------------------------------------------------------------

static void test_hashes()
{
    CHECK(name_hash("Model") == 0x5B724250, "%08X", name_hash("Model"));
    CHECK(name_hash("texture") == TYPE_TEXTURE, "texture");
    CHECK(name_hash("world") == WORLD, "world");
    CHECK(name_hash("TDB") == TYPE_TDB, "TDB");
    CHECK(name_hash("script") == TYPE_SCRIPT, "script");
    CHECK(hash_of("Bone_Head") == 0x705C4508, "Bone_Head");
    CHECK(hash_of("mc2vr_steering_wheel_r14") == 0x7D58EEA1, "r14");
    CHECK(hash_of("MODEL") == hash_of("model"), "case-folded");
    CHECK(hash_of("9C318A56") == 0x9C318A56 && hash_of("9c318a56") == 0x9C318A56, "hex");
    CHECK(hash_of("9C318A5") == name_hash("9C318A5"), "7 digits: a name");
    CHECK(hex8(0xAB) == "000000AB", "hex8");
}

static void test_pynum()
{
    using py::half_from_double;
    CHECK(half_from_double(1.0) == 0x3C00, "1.0");
    CHECK(half_from_double(-0.0) == 0x8000, "-0.0 keeps its sign");
    CHECK(half_from_double(65504.0) == 0x7BFF, "max");
    CHECK(throws([] { half_from_double(65520.0); }), "overflow");
    CHECK(half_from_double(1.0 + std::ldexp(1.0, -11)) == 0x3C00, "tie to even (down)");
    CHECK(half_from_double(1.0 + 3 * std::ldexp(1.0, -11)) == 0x3C02, "tie to even (up)");
    CHECK(half_from_double(std::ldexp(1.0, -24)) == 0x0001, "smallest subnormal");
    CHECK(half_from_double(std::ldexp(1.0, -26)) == 0x0000, "underflow");
    CHECK(py::half_to_double(0x3555) == 0.333251953125, "unpack");
    CHECK(py::repr(1.0) == "1.0", "%s", py::repr(1.0).c_str());
    CHECK(py::repr(0.1) == "0.1", "0.1");
    CHECK(py::repr(1e-05) == "1e-05", "%s", py::repr(1e-05).c_str());
    CHECK(py::repr(0.0001) == "0.0001", "0.0001");
    CHECK(py::repr(1e16) == "1e+16", "%s", py::repr(1e16).c_str());
    CHECK(py::repr(1234567890123456.0) == "1234567890123456.0", "%s", py::repr(1234567890123456.0).c_str());
    CHECK(py::repr(-0.0) == "-0.0", "-0.0");
    CHECK(py::repr(0.20000000298023224) == "0.20000000298023224", "f32 widened");
    CHECK(py::round_f32(double(0.2f)) == 0.2, "round_f32");
    CHECK(py::round_n(0.12345, 4) == 0.1235 || py::round_n(0.12345, 4) == 0.1234, "round");
    CHECK(py::round_n(2.675, 2) == 2.67, "round on the exact binary value");
    CHECK(std::signbit(py::round_n(-0.00001, 4)), "round keeps -0.0");
    // builtin sum: compensated since 3.12, an int prefix exact
    std::vector<py::Num> tenth(10, py::Num(0.1));
    CHECK(py::sum(tenth).d() == 1.0, "compensated: %.17g", py::sum(tenth).d());
    std::vector<py::Num> ints = {py::Num::integer(2), py::Num::integer(3)};
    CHECK(py::sum(ints).is_int && py::sum(ints).i == 5, "int sum");
    std::vector<py::Num> negzero = {py::Num(-0.0), py::Num(-0.0)};
    CHECK(!std::signbit(py::sum(negzero).d()), "0 + -0.0 = 0.0");
    double p[3] = {0, 0, 0}, q[3] = {3, 4, 12};
    CHECK(py::dist3(p, q) == 13.0, "dist");
}

static void test_ucfx_sges_wad()
{
    std::vector<Chunk> roots = {Chunk::leaf("INFO", {1, 2, 3}),
                                Chunk::node("GRP ", {Chunk::leaf("a   ", {4}), Chunk::node("sub ", {Chunk::leaf("b   ", {5, 6})})}),
                                Chunk::leaf("LAST", {})};
    Bytes f = ucfx_write(roots);
    auto back = ucfx_read(f);
    CHECK(ucfx_write(back) == f, "ucfx round trip");
    CHECK(back[1].kids[1].kids[0].data == Bytes({5, 6}), "nested leaf");
    Bytes bad = f;
    bad[bad.size() - 1] ^= 1;
    CHECK(throws([&] { ucfx_read(bad); }, "CSUM"), "CSUM mismatch detected");

    Bytes big(200000);
    for (std::size_t i = 0; i < big.size(); i++)
        big[i] = std::uint8_t((i * 2654435761u) >> 13);   // poorly compressible
    for (std::size_t i = 0; i < 70000; i++)
        big[i] = std::uint8_t(i % 7);                     // a compressible first segment
    // (not empty data: a 0-byte segment reads back as 64 KB, as in the reference; blocks hold at least their count)
    for (const Bytes &d : {Bytes(10, 0x41), big}) {
        Bytes s = sges_pack(d);
        CHECK(s.size() % SECTOR == 0, "sector padded");
        CHECK(sges_unpack(s.data(), s.size()) == d, "sges round trip (%zu B)", d.size());
    }

    fs::path dir = temp_dir("wad");
    std::vector<WadBlock> blocks = {{"blocks\\T\\a_P000_Q3.block", 0, {{0x11, TYPE_MODEL, Bytes(5000, 1)}, {0x22, TYPE_SCRIPT, {7}}}},
                                    {"blocks\\T\\b_P000_Q3.block", 0, {{0x33, TYPE_MODEL, {9, 9}}}}};
    std::vector<WadAsset> as = {{0x11, {0xFFFF, 0xFFFF, 0xFFFF, 0}, 19}, {0x33, {0xFFFF, 0xFFFF, 0xFFFF, 1}, 19}};
    Bytes wad = wad_write(blocks, as);
    write(dir / "t.wad", wad);
    WadReader r((dir / "t.wad").string());
    CHECK(r.paths().size() == 2 && r.paths()[1] == "blocks\\T\\b_P000_Q3.block", "paths");
    CHECK(r.trailer() == PTHS_TRAILER && r.salts() == TYPE_SALTS, "trailer, salts");
    CHECK(r.chunk("CSUM").b == 2, "CSUM count = most files in a block");
    CHECK(r.find_file(0x33) == Bytes({9, 9}), "find_file through ASET");
    CHECK(!r.find_file(0x22), "no ASET entry: not found");
    CHECK(r.find_file(0x11, TYPE_SCRIPT) == std::nullopt, "type must match");
    CHECK(((r.index()[0][2] >> 16) & 0x7FFF) == 2, "pages: ceil(5000 / 4096)");
}

static void test_flags()
{
    CHECK(material_flags_word(Value::array({Value::string("alpha_test"), Value::string("cast_shadow")})) == 0x88, "word");
    Value names = material_flags_names(0x2088);
    CHECK(names.arr.size() == 3 && names.arr[2].is_int() && names.arr[2].i == 0x2000, "unnamed bits as an integer");
    CHECK(material_flags_word(names) == 0x2088, "canonical round trip");
    CHECK(throws([] { material_flags_word(Value::array({Value::integer(0x80)})); }, "write it as"), "a named bit as an integer");
    CHECK(throws([] { material_flags_word(Value::array({Value::string("alpha_blend"), Value::string("additive")})); }, "conflicts"),
          "two values of one field");
    CHECK(throws([] { material_flags_word(Value::array({Value::string("nope")})); }, "unknown"), "unknown name");
    CHECK(material_flags_word(Value::array()) == 0, "empty");
}

// A mesh: an n x n grid of quads in XY, front +Z.
static RigidMesh grid(int n)
{
    RigidMesh m;
    for (int y = 0; y <= n; y++)
        for (int x = 0; x <= n; x++)
            m.verts.push_back({{x * 0.1, y * 0.1, 0.0}, {x / double(n), y / double(n)}, {0, 0, 1}});
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) {
            long long a = y * (n + 1) + x, b = a + 1, c = a + n + 1, d = c + 1;
            m.tris.push_back({a, b, d});
            m.tris.push_back({a, d, c});
        }
    return m;
}

static void test_rigid_model()
{
    RigidMesh m = grid(5);
    auto idx = triangles_to_strip(m.tris);
    CHECK(strip_triangles(idx).size() == m.tris.size(), "every triangle once");
    Material mat;
    mat.name = hash_of("test_material");
    mat.flags = 0x80;
    mat.shader = hash_of("PgDiffFP");
    Model model = build_model("test_model", m, mat.pack());
    Bytes data = model.serialize();
    Model back = Model::read(data);
    CHECK(back.serialize() == data, "a built model round-trips");
    CHECK(back.nodes.size() == 1 && back.nodes[0].hash == hash_of("test_model"), "one node, named");
    GeometryCheck g = check_geometry(back);
    CHECK(g.verts == 36 && g.triangles == 50 && g.front_facing == 50, "%s", g.str().c_str());
    CHECK(g.bbox[3] == 0.5, "bbox");
}

// A minimal LuaQ chunk (Mercenaries 2's: float numbers) holding `code` with `consts`.
static Bytes lua_chunk(const std::string &source, const std::vector<std::uint32_t> &code, const std::vector<std::string> &consts)
{
    Writer w;
    const std::uint8_t hdr[12] = {0x1b, 'L', 'u', 'a', 'Q', 0, 1, 4, 4, 4, 4, 0};
    w.bytes(hdr, 12);
    auto str = [&](const std::string &s) {
        w.u32(std::uint32_t(s.size() + 1));
        w.str(s);
        w.u8(0);
    };
    str(source);
    w.u32(0);
    w.u32(0);
    w.u8(0); w.u8(0); w.u8(2); w.u8(4);
    w.u32(std::uint32_t(code.size()));
    for (auto c : code) w.u32(c);
    w.u32(std::uint32_t(consts.size()));
    for (const auto &c : consts) {
        w.u8(4);
        str(c);
    }
    w.u32(0);   // protos
    w.u32(0);   // lines
    w.u32(0);   // locals
    w.u32(0);   // upvalue names
    return std::move(w.out);
}

static std::uint32_t abx(int op, int a, std::uint32_t bx) { return std::uint32_t(op) | (std::uint32_t(a) << 6) | (bx << 14); }

static void test_scripts()
{
    // GETGLOBAL r0 "import"; LOADK r1 "Foo"; SETGLOBAL r0 "Foo" (an import target: not counted);
    // GETGLOBAL r0 "inherit"; LOADK r1 "Base"; SETGLOBAL r0 "Mine"; SETGLOBAL r0 "Mine"
    Bytes chunk = lua_chunk("mymod",
                            {abx(5, 0, 0), abx(1, 1, 1), abx(7, 0, 1), abx(5, 0, 2), abx(1, 1, 3), abx(7, 0, 4), abx(7, 0, 4),
                             0x0080001E},
                            {"import", "Foo", "inherit", "Base", "Mine"});
    auto [info, deps] = info_deps("mymod", chunk);
    Bytes want_info = {5, 5, 0, 'm', 'y', 'm', 'o', 'd', 0, 1, 0, 1};
    CHECK(info == want_info, "INFO: 1 global, 1 inherit");
    CHECK(deps && deps->size() == 9 && (*deps)[0] == 2 && rd_u32(&(*deps)[1]) == hash_of("foo") &&
              rd_u32(&(*deps)[5]) == hash_of("base"),
          "DEPS: the lowercased targets in code order");
    Bytes file = script_file("mymod", chunk);
    auto tags = read_script_file(file);
    CHECK(tags.size() == 3 && tags["BINN"] == chunk, "INFO, DEPS, BINN");
    CHECK(throws([&] { info_deps("other", chunk); }, "chunk named"), "chunk name must be the module");
    Bytes plain = lua_chunk("p", {0x0080001E}, {});
    CHECK(read_script_file(script_file("p", plain)).count("DEPS") == 0, "no DEPS when empty");
    std::string src = "a\n-- mc2vr {\nvr\n  --  mc2vr }  \nb\n";
    CHECK(strip_vr(src) == "a\nb\n", "strip_vr");
    CHECK(has_vr(src) && !has_vr("a\n"), "has_vr");
    CHECK(throws([] { strip_vr("-- mc2vr {\n"); }, "never closed"), "unclosed region");
}

// A toy kind for the resolver: every key is a string; tables are tables.
struct ToySchema : Schema {
    std::string kind() const override { return "toy"; }
    std::pair<Key, std::string> canon(const Path &path, const std::string &key, const Value *) const override
    {
        if (key == "bad")
            throw InheritError("bad key");
        (void)path;
        return {Key::of(key), key};
    }
    Table stock(const std::string &name, const Asset &) const override
    {
        SourceRef src = make_source("stock " + name, true);
        Table t(src);
        Table a(src);
        a.set_leaf(Key::of("x"), "x", Value::integer(1), src);
        a.set_leaf(Key::of("y"), "y", Value::integer(2), src);
        t.set_table(Key::of("a"), "a", std::move(a));
        t.set_table(Key::of("b"), "b", Table(src));
        return t;
    }
    std::optional<std::string> removable(const Path &path) const override
    {
        return path.size() == 1 ? std::nullopt : std::optional<std::string>("only top-level keys");
    }
};

static void test_toml_and_inheritance()
{
    Value v = parse_toml("z = 1\na = 2.5\n[t]\nq = [1, \"x\"]\n[t.s]\nk = true\n");
    CHECK(v.table.size() == 3 && v.table[0].first == "a" && v.table[1].first == "t" && v.table[2].first == "z",
          "keys sorted (document order carries no meaning)");
    CHECK(parse_toml("x = 0.1\ny = -0.0\nz = 1e-7\n").get("x")->f == 0.1 && std::signbit(parse_toml("y = -0.0\n").get("y")->f),
          "floats: correctly rounded, signed zero");
    CHECK(v.get("a")->is_float() && v.get("a")->f == 2.5, "float");
    CHECK(v.get("t")->get("q")->arr[1].s == "x", "array");
    CHECK(throws([] { parse_toml("x = \n"); }), "syntax error");

    fs::path dir = temp_dir("inherit");
    write(dir / "package.toml", "");
    write(dir / "rigs/f1.toml", "kind = \"model_fragment\"\n[a]\nx = 10\nw = 5\n[c]\nn = 1\n");
    write(dir / "rigs/f2.toml", "kind = \"model_fragment\"\n[a]\nx = 20\n");
    write(dir / "models/thing.toml",
          "kind = \"model\"\ninherits = \"thing\"\ninclude = [\"rigs/f1\", \"rigs/f2\"]\nremove = [\"b\"]\n[a]\ny = 3\n");
    Assets assets(dir);
    CHECK(assets.block() == DEFAULT_BLOCK, "default block");
    CHECK(assets.fragments().size() == 2 && assets.assets().size() == 1, "discovery");
    CHECK(assets.included_by("rigs/f2").size() == 1, "included_by");
    CHECK(assets.override_block("thing") == "blocks\\MC2VR\\thing_P000_Q3.block", "override block");
    const Asset &a = assets.assets()[0];
    ToySchema schema;
    // `fragment` checks the fragment kind against the schema's kind: give the toy the model's
    struct ModelToy : ToySchema {
        std::string kind() const override { return "model"; }
    } mschema;
    Table t = resolve(a, mschema, assets);
    const Table *ta = t.table(Key::of("a"));
    CHECK(ta && ta->items.size() == 3, "a: x, y, w");
    CHECK(ta->items[0].key.str == "x" && ta->items[0].value.i == 20 && ta->items[0].source->label == "rigs/f2.toml",
          "a later include wins, the key keeps its place");
    CHECK(ta->items[1].key.str == "y" && ta->items[1].value.i == 3 && ta->items[1].source->label == "models/thing.toml",
          "the file wins over the stock value");
    CHECK(ta->items[2].key.str == "w" && ta->items[2].source->label == "rigs/f1.toml", "new keys after inherited ones");
    CHECK(!t.contains(Key::of("b")), "removed");
    CHECK(t.table(Key::of("c")) && t.items.back().key.str == "c", "a fragment's new table");
    CHECK(ta->source_stock(), "a merged table keeps its creator (stock)");
    std::string d = dump(t);
    CHECK(d.find("x = 20") == 0 || d.find("[a]") == 0, "%s", d.c_str());
    CHECK(d.find("# rigs/f2.toml") != std::string::npos, "dump carries the layer");
    // remove errors
    Table t2 = mschema.stock("thing", a);
    CHECK(throws([&] { remove(t2, "a.x", mschema); }, "only top-level"), "not removable");
    CHECK(throws([&] { remove(t2, "nope", mschema); }, "nothing inherited"), "nothing to remove");
    CHECK(parse_path("materials.\"DefaultLib.hair\".flags") ==
              std::vector<std::string>({"materials", "DefaultLib.hair", "flags"}),
          "quoted remove path");
    CHECK(throws([&] { layer(parse_toml("[a]\nbad = 1\n"), make_source("x"), schema); }, "bad key"), "canon errors");
    (void)schema;
}

// A minimal glTF binary: one triangle (or a quad), material "mat".
static Bytes glb_quad()
{
    std::vector<float> pos = {0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0};
    std::vector<float> nrm = {0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1};
    std::vector<float> uv = {0, 0, 1, 0, 1, 1, 0, 1};
    std::vector<std::uint16_t> idx = {0, 1, 2, 0, 2, 3};
    Writer bin;
    bin.bytes(pos.data(), pos.size() * 4);
    bin.bytes(nrm.data(), nrm.size() * 4);
    bin.bytes(uv.data(), uv.size() * 4);
    bin.bytes(idx.data(), idx.size() * 2);
    std::string json =
        R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],)"
        R"("nodes":[{"mesh":0,"translation":[0,0,0.5],"rotation":[0,0,0,1]}],)"
        R"("materials":[{"name":"mat"}],)"
        R"("meshes":[{"name":"m","primitives":[{"attributes":{"POSITION":0,"NORMAL":1,"TEXCOORD_0":2},"indices":3,"material":0}]}],)"
        R"("buffers":[{"byteLength":140}],)"
        R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":48},{"buffer":0,"byteOffset":48,"byteLength":48},)"
        R"({"buffer":0,"byteOffset":96,"byteLength":32},{"buffer":0,"byteOffset":128,"byteLength":12}],)"
        R"("accessors":[{"bufferView":0,"componentType":5126,"count":4,"type":"VEC3"},)"
        R"({"bufferView":1,"componentType":5126,"count":4,"type":"VEC3"},)"
        R"({"bufferView":2,"componentType":5126,"count":4,"type":"VEC2"},)"
        R"({"bufferView":3,"componentType":5123,"count":6,"type":"SCALAR"}]})";
    while (json.size() % 4)
        json += ' ';
    while (bin.out.size() % 4)
        bin.u8(0);
    Writer w;
    w.str("glTF");
    w.u32(2);
    w.u32(std::uint32_t(12 + 8 + json.size() + 8 + bin.out.size()));
    w.u32(std::uint32_t(json.size()));
    w.str("JSON");
    w.str(json);
    w.u32(std::uint32_t(bin.out.size()));
    w.str(std::string("BIN\0", 4));
    w.bytes(bin.out);
    return std::move(w.out);
}

static void test_package()
{
    fs::path dir = temp_dir("package");
    write(dir / "assets/package.toml", "block = 'blocks\\T\\t_P000_Q3.block'\n");
    write(dir / "assets/models/quad.toml",
          "kind = \"rigid_model\"\nsource = \"quad.blend\"\nvariants = { range = [1, 3], reference = 2 }\n"
          "[materials.quad_mat]\nblender_material = \"mat\"\nshader = \"PgDiffFP\"\ntextures = [\"tex\"]\n");
    write(dir / "assets/scripts/MyMod.toml", "kind = \"script\"\nsource = \"MyMod.lua\"\n");
    write(dir / "assets/models/pmc_x.toml", "kind = \"model\"\ninherits = \"pmc_x\"\n");
    write(dir / "glb/quad.glb", glb_quad());
    write(dir / "luac/mymod.luac", lua_chunk("mymod", {0x0080001E}, {}));
    Assets assets(dir / "assets");
    CHECK(assets.model_names() == std::vector<std::string>({"quad_r1", "quad_r2", "quad_r3"}), "variants");
    CHECK(assets.scripts().size() == 1 && assets.scripts()[0].first == "mymod", "script names lowercase");
    CHECK(assets.sources().size() == 1 && assets.sources()[0].filename() == "quad.blend", "sources");
    BuildOptions opt{dir / "glb", dir / "luac", std::nullopt};
    BuildOutput out = build_package(assets, opt);
    CHECK(out.models == 3 && out.scripts == 1 && out.overrides == 0 && !out.world, "counts");
    CHECK(out.messages.size() == 1 && out.messages[0].find("1 overridden stock model(s)") != std::string::npos,
          "the override skipped without game data");
    CHECK(build_package(assets, opt).wad == out.wad, "deterministic");
    write(dir / "out.wad", out.wad);
    std::map<std::uint32_t, std::string> names;
    for (const auto &n : assets.model_names())
        names[name_hash(n)] = n;
    std::vector<std::string> report = verify_wad((dir / "out.wad").string(), names, false);
    CHECK(report.size() == 7, "verify: %zu lines", report.size());
    CHECK(report[3].find("quad_r1") != std::string::npos && report[3].find("'front_facing': 2") != std::string::npos,
          "%s", report[3].c_str());
    // the r2 variant is the source at scale 1: the translation moved it to z 0.5
    Model r2 = Model::read(out.files[1].second);
    // engine = (x, -z, y) of glTF: the translation z 0.5 is engine y -0.5, glTF y 0..1 engine z
    CHECK(r2.info.bbox[1] == -0.5 && r2.info.bbox[4] == -0.5, "engine y = -glTF z: %g", r2.info.bbox[4]);
    CHECK(r2.info.bbox[2] == 0.0 && r2.info.bbox[5] == 1.0 && r2.info.bbox[3] == 1.0, "engine z = glTF y");
    CHECK(r2.materials[0].name == hash_of("quad_mat") && r2.materials[0].textures[0] == hash_of("tex"), "material");
    CHECK(throws([&] { BuildOptions o2 = opt; o2.script_dir = dir; build_package(assets, o2); }, "compile the script first"),
          "missing chunk");
}

// A synthetic template database: Name, a single-row component Foo {int, float, 3-bit field},
// a multi-row link component Dock, a fieldless flag type Tag.
static Bytes synthetic_world()
{
    auto comp = [](const std::string &name, std::uint32_t flags, std::uint32_t row_size,
                   std::vector<std::array<std::uint32_t, 4>> fields, std::vector<std::pair<std::vector<std::uint32_t>, Bytes>> groups) {
        Writer info;
        info.str(name);
        info.u8(0);
        info.u32(name_hash(name));
        info.u32(1);
        info.u32(std::uint32_t(groups.size()));
        info.u32(flags);
        Writer schm;
        schm.u32(std::uint32_t(fields.size()));
        schm.u32(row_size);
        for (auto &f : fields)
            for (auto x : f)
                schm.u32(x);
        Writer data;
        for (auto &[ids, row] : groups) {
            data.u32(std::uint32_t(ids.size()));
            for (auto i : ids)
                data.u32(i);
            data.bytes(row);
        }
        return Chunk::node("COMP", {Chunk::leaf("info", info.out), Chunk::leaf("schm", schm.out), Chunk::leaf("data", data.out)});
    };
    auto row = [](std::int32_t i, float f, std::uint8_t bits) {
        Writer w;
        w.i32(i);
        w.f32(f);
        w.u8(bits);
        w.zeros(3);
        return w.out;
    };
    const std::uint32_t A = 0x80000001, B = 0x80000002;
    std::vector<Chunk> roots;
    roots.push_back(comp("Name", 0, 4, {{8, name_hash("Name"), 0, 0}},
                         {{{A}, Bytes{'A', 'l', 'p', 'h', 'a', 0}}, {{B}, Bytes{'B', 'e', 't', 'a', 0}}}));
    roots.push_back(comp("Foo", 0, 12,
                         {{5, name_hash("Count"), 0, 0}, {7, name_hash("Speed"), 0, 4}, {2, name_hash("Mode"), 0, (3u << 24) | (2u << 16) | 8}},
                         {{{A, B}, row(5, 1.5f, 0x04)}}));
    Writer d1, d2;
    d1.f32(1.0);
    d1.u32(0x11);
    d2.f32(2.0);
    d2.u32(0x22);
    roots.push_back(comp("Dock", 1, 8, {{7, name_hash("priority"), 0, 0}, {9, name_hash("Hardpoint"), 0, 4}},
                         {{{A}, d1.out}, {{A}, d2.out}}));
    Writer flgt;
    flgt.u32(4);
    for (const char *n : {"Name", "Foo", "Dock", "Tag"}) {
        flgt.u32(0);
        flgt.str(n);
        flgt.u8(0);
    }
    roots.push_back(Chunk::leaf("flgt", flgt.out));
    Writer flgs;
    flgs.u32(2);
    for (auto [id, bits] : {std::pair{A, 0x0Fu}, std::pair{B, 0x03u}}) {
        flgs.u32(id);
        flgs.u8(std::uint8_t(bits));
        flgs.zeros(31);
    }
    roots.push_back(Chunk::leaf("flgs", flgs.out));
    Writer uniq;
    uniq.u32(2);
    uniq.u32(A);
    uniq.u32(B);
    roots.push_back(Chunk::leaf("UNIQ", uniq.out));
    return ucfx_write(roots);
}

static void test_templates()
{
    Bytes stock = synthetic_world();
    World w(stock);
    CHECK(w.serialize() == stock, "world round trip");
    CHECK(w.multi.count("Dock") && !w.multi.count("Foo"), "multi-row detection (link flag)");
    CHECK(w.template_id("Alpha") == 0x80000001, "Name lookup");
    CHECK(w.has_flag(0x80000001, "Tag") && !w.has_flag(0x80000002, "Tag"), "flags");

    fs::path dir = temp_dir("templates");
    write(dir / "package.toml", "");
    write(dir / "rigs/tf.toml", "kind = \"template_fragment\"\n[Foo]\nSpeed = 9.0\n");
    write(dir / "templates/Beta.toml",
          "kind = \"template\"\ninherits = \"Beta\"\ninclude = [\"rigs/tf\"]\n[Foo]\nMode = 3\n[Tag]\n");
    write(dir / "templates/Alpha.toml",
          "kind = \"template\"\ninherits = \"Alpha\"\nremove = [\"Tag\"]\n"
          "[[Dock]]\npriority = 2.0\nHardpoint = \"00000022\"\n[[Dock]]\npriority = 0.5\nHardpoint = \"HP_X\"\n");
    write(dir / "templates/Gamma.toml", "kind = \"template\"\ninherits = \"Beta\"\nid = \"8000F001\"\n[Foo]\nCount = -2\n");
    Assets assets(dir);
    std::vector<TemplateReport> rep;
    Bytes out = build_world(stock, assets.templates(), assets, &rep);
    World o(out);
    const std::uint32_t A = 0x80000001, B = 0x80000002, G = 0x8000F001;
    CHECK(rep.size() == 3 && rep[2].id == G, "overrides first, then derived");
    const Comp *foo = o.comp("Foo");
    auto beta = foo->rows(B);
    CHECK(beta.size() == 1 && rd_f32(&beta[0][4]) == 9.0f && ((beta[0][8] >> 2) & 7) == 3, "Beta: fragment + own field");
    CHECK(foo->rows(A).size() == 1 && rd_f32(&foo->rows(A)[0][4]) == 1.5f, "Alpha leaves the shared group intact");
    CHECK(o.has_flag(B, "Tag") && !o.has_flag(A, "Tag"), "flag-only component added / removed");
    auto dock = o.comp("Dock")->rows(A);
    CHECK(dock.size() == 2 && rd_f32(&dock[0][0]) == 2.0f && rd_f32(&dock[1][0]) == 0.5f && rd_u32(&dock[1][4]) == hash_of("HP_X"),
          "Dock: the array replaces the rows (row 0 dropped, row 1 restated, a new row)");
    CHECK(dock[0] == Bytes({0, 0, 0, 0x40, 0x22, 0, 0, 0}), "a restated row: its stock bytes");
    auto gamma = foo->rows(G);
    CHECK(gamma.size() == 1 && rd_i32(&gamma[0][0]) == -2 && ((gamma[0][8] >> 2) & 7) == 3, "derived: inherits our override");
    CHECK(o.template_id("Gamma") == G && o.uniq.back() == G && o.flgs.count(G), "derived: Name, UNIQ, flgs");
    // errors
    write(dir / "templates/Alpha.toml", "kind = \"template\"\ninherits = \"Alpha\"\n[Dock.x]\npriority = 1.0\n");
    CHECK(throws([&] { Assets a2(dir); build_world(stock, a2.templates(), a2); }, "an array of rows ([[Dock]])"), "keyed rows");
    write(dir / "templates/Alpha.toml", "kind = \"template\"\ninherits = \"Alpha\"\nremove = [\"Dock.0\"]\n");
    CHECK(throws([&] { Assets a2(dir); build_world(stock, a2.templates(), a2); }, "rows aren't removed one by one"), "row removal");
    write(dir / "templates/Alpha.toml", "kind = \"template\"\ninherits = \"Alpha\"\nDock = []\n");
    {
        Assets a2(dir);
        World o2(build_world(stock, a2.templates(), a2));
        CHECK(o2.comp("Dock")->rows(A).empty() && o2.has_flag(A, "Dock"), "an empty array: no rows, the component kept");
    }
    write(dir / "templates/Alpha.toml", "kind = \"template\"\ninherits = \"Alpha\"\n[[Dock]]\nNope = 1\n");
    CHECK(throws([&] { Assets a2(dir); build_world(stock, a2.templates(), a2); }, "[Dock[0]] Dock has no field 'Nope'"), "a row's field");
    write(dir / "templates/Alpha.toml", "kind = \"template\"\ninherits = \"Alpha\"\n[Foo]\nMode = 8\n");
    CHECK(throws([&] { Assets a2(dir); build_world(stock, a2.templates(), a2); }, "doesn't fit 3 bit(s)"), "bitfield width");
    write(dir / "templates/Alpha.toml", "kind = \"template\"\ninherits = \"Alpha\"\n[Foo]\nNope = 1\n");
    CHECK(throws([&] { Assets a2(dir); build_world(stock, a2.templates(), a2); }, "Foo has no field 'Nope'"), "unknown field");
}

int main()
{
    test_hashes();
    test_pynum();
    test_ucfx_sges_wad();
    test_flags();
    test_rigid_model();
    test_scripts();
    test_toml_and_inheritance();
    test_package();
    test_templates();
    std::printf("%s: %d checks, %d failed\n", g_fail ? "FAIL" : "OK", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
