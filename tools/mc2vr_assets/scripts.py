"""Script assets: the game's compiled Lua scripts (docs/mod_scripts.md; format:
docs/reverse_engineering/gui_scripts.md).

A script file is a UCFX tree, as the script loader (FUN_0059cf80) reads it:
  INFO  u8 5, u16 name length, the name + NUL, u16 X, u8 Y
        X: the number of distinct globals the main chunk assigns, other than import/inherit
           targets (the layouts' `else` stubs, `MrxGuiBase = {}`) (the rule 603 of vz.wad's
           645 distinct script files follow; no plaintext reader found), Y: the number of
           inherit() calls (645 of 645)
  DEPS  u8 n, n module name hashes (lowercased): the import()/inherit() targets, one per call
        in code order, repeats kept (645 of 645); the loader requests each. Absent when n = 0,
        as in the stock files.
  BINN  the Lua 5.1 chunk (float lua_Number), compiled by tools/luac (mc2vr_luac)

Script sources are faithful transcriptions of stock modules (the chunk name is the module
name) with the VR changes in marked regions:
  -- mc2vr {
  ...
  -- mc2vr }
strip_vr() removes them: the result compiles to the stock chunk, apart from line numbers
(the sources are formatted for reading; check-scripts).
"""
import re
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import lua_dis  # noqa: E402
from .formats import Chunk, hash_of, name_hash, ucfx_write  # noqa: E402

TYPE_SCRIPT = name_hash(b"script")   # 42498680
ASSET_CLASS_SCRIPT = 35               # ASET type class of a script
INFO_VERSION = 5

VR_BEGIN = re.compile(r"^\s*--\s*mc2vr\s*\{\s*$")
VR_END = re.compile(r"^\s*--\s*mc2vr\s*\}\s*$")


class ScriptError(ValueError):
    pass


def strip_vr(text, path="<source>"):
    """The source without its `-- mc2vr {` ... `-- mc2vr }` regions (markers included)."""
    out, inside, start = [], False, 0
    for n, line in enumerate(text.splitlines(keepends=True), 1):
        if VR_BEGIN.match(line):
            if inside:
                raise ScriptError(f"{path}:{n}: nested `-- mc2vr {{` (open since line {start})")
            inside, start = True, n
        elif VR_END.match(line):
            if not inside:
                raise ScriptError(f"{path}:{n}: `-- mc2vr }}` without an open region")
            inside = False
        elif not inside:
            out.append(line)
    if inside:
        raise ScriptError(f"{path}: `-- mc2vr {{` at line {start} is never closed")
    return "".join(out)


def has_vr(text):
    return any(VR_BEGIN.match(line) for line in text.splitlines())


def _calls(p, acc):
    """(function, module) for every import/inherit/dynamic_import("name") call, in code order."""
    for pc, ins in enumerate(p.code):
        op, a, _, _, bx, _ = lua_dis.fields(ins)
        if lua_dis.OPS[op] == "GETGLOBAL" and p.consts[bx] in ("import", "inherit", "dynamic_import") \
                and pc + 1 < len(p.code):
            op2, a2, _, _, bx2, _ = lua_dis.fields(p.code[pc + 1])
            if lua_dis.OPS[op2] == "LOADK" and a2 == a + 1 and isinstance(p.consts[bx2], str):
                acc.append((p.consts[bx], p.consts[bx2]))
    for s in p.protos:
        _calls(s, acc)
    return acc


def info_deps(name, chunk):
    """(INFO bytes, DEPS bytes or None) for a compiled chunk named `name`."""
    main, end = lua_dis.parse_chunk(chunk, 0)
    if end != len(chunk):
        raise ScriptError(f"{name}: trailing bytes after the chunk")
    if main.source != name:
        raise ScriptError(f"{name}: chunk named {main.source!r} (compile with the module name)")
    calls = _calls(main, [])
    targets = {module.lower() for _, module in calls}
    globals_set = set()
    for ins in main.code:
        op, _, _, _, bx, _ = lua_dis.fields(ins)
        if lua_dis.OPS[op] == "SETGLOBAL" and main.consts[bx].lower() not in targets:
            globals_set.add(main.consts[bx])
    deps = [hash_of(module.lower()) for fn, module in calls if fn != "dynamic_import"]
    inherits = sum(1 for fn, _ in calls if fn == "inherit")
    raw = name.encode("latin-1")
    if len(globals_set) > 0xFFFF or inherits > 0xFF or len(deps) > 0xFF:
        raise ScriptError(f"{name}: INFO/DEPS field overflow")
    info = struct.pack("<BH", INFO_VERSION, len(raw)) + raw + b"\0" + struct.pack("<HB", len(globals_set), inherits)
    dep = struct.pack(f"<B{len(deps)}I", len(deps), *deps) if deps else None
    return info, dep


def script_file(name, chunk):
    """The UCFX script file for a compiled chunk."""
    info, deps = info_deps(name, chunk)
    roots = [Chunk("INFO", info)]
    if deps is not None:
        roots.append(Chunk("DEPS", deps))
    roots.append(Chunk("BINN", chunk))
    return ucfx_write(roots)


def read_script_file(data):
    """{tag: bytes} of a script file."""
    from .formats import ucfx_read
    return {c.tag: bytes(c.data) for c in ucfx_read(data)}
