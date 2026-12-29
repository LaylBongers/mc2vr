// Script assets: the game's compiled Lua scripts (docs/mod_scripts.md, format:
// docs/reverse_engineering/gui_scripts.md). A script file is a UCFX tree {INFO, DEPS (absent when
// empty), BINN (the Lua 5.1 chunk, float lua_Number)}; INFO and DEPS are derived from the chunk.
// Compiling stays tools/luac (mc2vr_luac); this packs its output.
#pragma once

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "assets/common.hpp"

namespace mc2vr::assets {

struct ScriptError : Error {
    using Error::Error;
};

inline const std::uint32_t TYPE_SCRIPT = 0x42498680;   // name_hash("script")
inline const std::uint32_t ASSET_CLASS_SCRIPT = 35;     // ASET type class of a script

namespace lua {

// A Lua 5.1 constant (Mercenaries 2's chunks: int 4, size_t 4, instruction 4, lua_Number float).
struct Const {
    enum class Kind { Nil, Bool, Number, String } kind = Kind::Nil;
    bool b = false;
    double n = 0;
    std::string s;   // latin-1 bytes
};

// A local variable's debug info: its name and the pc range it is live in.
struct Local {
    std::string name;   // latin-1 bytes
    int start_pc = 0, end_pc = 0;
};

// A function prototype. Of the debug info, line numbers are dropped (our sources are formatted for
// reading); local and upvalue names are kept (check-scripts compares them).
struct Proto {
    std::optional<std::string> source;
    int line = 0, last_line = 0;
    int nups = 0, params = 0, vararg = 0, max_stack = 0;
    std::vector<std::uint32_t> code;
    std::vector<Const> consts;
    std::vector<Proto> protos;
    std::vector<Local> locals;
    std::vector<std::string> upvalues;   // upvalue names (latin-1 bytes)
};

// (main function, end offset) of the chunk at `off`.
std::pair<Proto, std::size_t> parse_chunk(const Bytes &data, std::size_t off = 0);

}  // namespace lua

// The source as stock: its `-- mc2vr {` ... `-- mc2vr }` regions removed
// (markers included). A replace region, `-- mc2vr {` new code `-- mc2vr stock`
// the stock lines each commented `-- ...` `-- mc2vr }`, gives its stock lines
// uncommented in its place.
std::string strip_vr(const std::string &text, const std::string &path = "<source>");
bool has_vr(const std::string &text);

// (INFO bytes, DEPS bytes or nullopt) for a compiled chunk named `name`.
std::pair<Bytes, std::optional<Bytes>> info_deps(const std::string &name, const Bytes &chunk);
// The UCFX script file for a compiled chunk.
Bytes script_file(const std::string &name, const Bytes &chunk);
// {tag: bytes} of a script file.
std::map<std::string, Bytes> read_script_file(const Bytes &data);

}  // namespace mc2vr::assets
