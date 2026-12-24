#!/usr/bin/env python3
"""Mercenaries 2's compiled Lua 5.1 scripts (LuaQ chunks): list, disassemble,
compare. docs/reverse_engineering/gui_scripts.md, docs/mod_scripts.md.

Usage:
  lua_dis.py <file> list                      chunk offsets and names (a wad block or a .luac)
  lua_dis.py <file> <chunk name>              disassembly, constants and locals resolved
  lua_dis.py compare <a> <a chunk> <b> <b chunk> [--names | --debug]
                                              first difference, or "identical"; exit 1 on a
                                              difference. Plain: code, constants, prototype
                                              shape (params, vararg, upvalue count, max stack).
                                              --names adds local names and ranges, upvalue
                                              names and the source name; --debug also line
                                              numbers.

The game's chunks use int 4, size_t 4, instruction 4, lua_Number = float (4),
so stock luac5.1 -l can't read them. Extract blocks with tools/wad_extract.py.
"""
import re
import struct
import sys
from dataclasses import dataclass, field

OPS = ("MOVE LOADK LOADBOOL LOADNIL GETUPVAL GETGLOBAL GETTABLE SETGLOBAL SETUPVAL SETTABLE "
       "NEWTABLE SELF ADD SUB MUL DIV MOD POW UNM NOT LEN CONCAT JMP EQ LT LE TEST TESTSET CALL "
       "TAILCALL RETURN FORLOOP FORPREP TFORLOOP SETLIST CLOSE CLOSURE VARARG").split()


@dataclass
class Proto:
    source: str
    line: int
    last_line: int
    nups: int
    params: int
    vararg: int
    max_stack: int
    code: list
    consts: list
    protos: list
    lines: list
    locals: list = field(default_factory=list)   # (name, startpc, endpc)
    upnames: list = field(default_factory=list)


class Reader:
    def __init__(self, data, pos):
        self.d = data
        self.p = pos

    def u8(self):
        v = self.d[self.p]
        self.p += 1
        return v

    def i32(self):
        v = struct.unpack_from('<i', self.d, self.p)[0]
        self.p += 4
        return v

    def u32(self):
        v = struct.unpack_from('<I', self.d, self.p)[0]
        self.p += 4
        return v

    def f32(self):
        v = struct.unpack_from('<f', self.d, self.p)[0]
        self.p += 4
        return v

    def string(self):
        n = self.i32()
        if n == 0:
            return None
        v = self.d[self.p:self.p + n - 1].decode('latin-1')
        self.p += n
        return v


HEADER = b'\x1bLuaQ\x00\x01\x04\x04\x04\x04\x00'


def parse_function(r):
    source = r.string()
    line, last = r.i32(), r.i32()
    nups, params, vararg, max_stack = r.u8(), r.u8(), r.u8(), r.u8()
    code = [r.u32() for _ in range(r.i32())]
    consts = []
    for _ in range(r.i32()):
        t = r.u8()
        if t == 0:
            consts.append(None)
        elif t == 1:
            consts.append(bool(r.u8()))
        elif t == 3:
            consts.append(r.f32())
        elif t == 4:
            consts.append(r.string())
        else:
            raise ValueError(f'constant type {t} at {r.p:#x}')
    protos = [parse_function(r) for _ in range(r.i32())]
    lines = [r.i32() for _ in range(r.i32())]
    locs = [(r.string(), r.i32(), r.i32()) for _ in range(r.i32())]
    upnames = [r.string() for _ in range(r.i32())]
    return Proto(source, line, last, nups, params, vararg, max_stack, code, consts, protos, lines,
                 locs, upnames)


def parse_chunk(data, off):
    """(Proto, end offset) of the chunk at off."""
    if data[off:off + 12] != HEADER:
        raise ValueError(f'not a Mercenaries 2 LuaQ header at {off:#x}: {data[off:off + 12].hex()}')
    r = Reader(data, off + 12)
    return parse_function(r), r.p


def chunks(data):
    for m in re.finditer(rb'\x1bLuaQ', data):
        s = m.start()
        n = struct.unpack_from('<i', data, s + 12)[0]
        yield s, data[s + 16:s + 15 + n].decode('latin-1')


def find_chunk(data, name):
    for off, n in chunks(data):
        if n == name:
            return parse_chunk(data, off)[0]
    sys.exit(f'no chunk {name!r}')


def fields(ins):
    op = ins & 0x3f
    a = (ins >> 6) & 0xff
    c = (ins >> 14) & 0x1ff
    b = (ins >> 23) & 0x1ff
    bx = ins >> 14
    return op, a, b, c, bx, bx - 131071


def format_ins(p, pc):
    op, a, b, c, bx, sbx = fields(p.code[pc])
    o = OPS[op]
    K = p.consts

    def rk(x):
        return repr(K[x - 256]) if x >= 256 else f'r{x}'

    if o in ('LOADK', 'GETGLOBAL', 'SETGLOBAL'):
        args = f'r{a} {K[bx]!r}'
    elif o in ('GETTABLE', 'SELF'):
        args = f'r{a} r{b} {rk(c)}'
    elif o == 'SETTABLE':
        args = f'r{a} {rk(b)} {rk(c)}'
    elif o in ('ADD', 'SUB', 'MUL', 'DIV', 'MOD', 'POW', 'EQ', 'LT', 'LE'):
        args = f'{a} {rk(b)} {rk(c)}'
    elif o in ('JMP', 'FORLOOP', 'FORPREP'):
        args = f'{sbx:+d}'
    elif o == 'CLOSURE':
        args = f'r{a} proto{bx}'
    elif o in ('GETUPVAL', 'SETUPVAL'):
        args = f'r{a} up {p.upnames[b] if b < len(p.upnames) else b}'
    else:
        args = f'{a} {b} {c}'
    line = p.lines[pc] if pc < len(p.lines) else 0
    return f'{pc:3d} [{line}] {o:<9s} {args}'


def disassemble(p, depth=0, name='main', out=None):
    out = [] if out is None else out
    ind = '  ' * depth
    out.append(f'{ind}function {name} line {p.line} params {p.params} ups {p.upnames}')
    if p.locals:
        out.append(f'{ind}  locals: ' + ' '.join(f'{n}[{s}-{e}]' for n, s, e in p.locals))
    for pc in range(len(p.code)):
        out.append(f'{ind}  {format_ins(p, pc)}')
    for i, sub in enumerate(p.protos):
        disassemble(sub, depth + 1, f'{name}/{i}', out)
    return out


def same_const(x, y):
    return type(x) is type(y) and (x == y or (isinstance(x, float) and struct.pack('<f', x) == struct.pack('<f', y)))


def compare(a, b, debug, path='main'):
    """First difference as a list of report lines, or [] if equal. debug: False (code,
    constants, shape), 'names' (also local names and ranges, upvalue names, the source name:
    the debug info that doesn't depend on source layout) or True (also line numbers)."""
    for attr in ('params', 'vararg', 'nups', 'max_stack'):
        if getattr(a, attr) != getattr(b, attr):
            return [f'{path}: {attr} {getattr(a, attr)} != {getattr(b, attr)}']
    for pc in range(min(len(a.code), len(b.code))):
        if a.code[pc] != b.code[pc]:
            return [f'{path}: code differs at pc {pc}', f'  a: {format_ins(a, pc)}', f'  b: {format_ins(b, pc)}']
    if len(a.code) != len(b.code):
        return [f'{path}: code length {len(a.code)} != {len(b.code)}']
    if len(a.consts) != len(b.consts):
        return [f'{path}: constant count {len(a.consts)} != {len(b.consts)}']
    for i, (x, y) in enumerate(zip(a.consts, b.consts)):
        if not same_const(x, y):
            return [f'{path}: constant {i}: {x!r} != {y!r}']
    if len(a.protos) != len(b.protos):
        return [f'{path}: prototype count {len(a.protos)} != {len(b.protos)}']
    if debug:
        for attr in ('source', 'upnames', 'locals') + (('line', 'last_line') if debug is True else ()):
            if getattr(a, attr) != getattr(b, attr):
                return [f'{path}: {attr} {getattr(a, attr)!r} != {getattr(b, attr)!r}']
    if debug is True:
        for pc, (x, y) in enumerate(zip(a.lines, b.lines)):
            if x != y:
                return [f'{path}: line info differs at pc {pc}: {x} != {y}', f'  {format_ins(a, pc)}']
        if len(a.lines) != len(b.lines):
            return [f'{path}: line info length {len(a.lines)} != {len(b.lines)}']
    for i, (x, y) in enumerate(zip(a.protos, b.protos)):
        diff = compare(x, y, debug, f'{path}/{i} (line {x.line})')
        if diff:
            return diff
    return []


def main():
    if len(sys.argv) >= 6 and sys.argv[1] == 'compare':
        a = find_chunk(open(sys.argv[2], 'rb').read(), sys.argv[3])
        b = find_chunk(open(sys.argv[4], 'rb').read(), sys.argv[5])
        flags = sys.argv[6:]
        diff = compare(a, b, True if '--debug' in flags else 'names' if '--names' in flags else False)
        print('\n'.join(diff) if diff else 'identical')
        sys.exit(1 if diff else 0)
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    data = open(sys.argv[1], 'rb').read()
    if sys.argv[2] == 'list':
        for off, name in chunks(data):
            print(f'{off:#10x} {name}')
        return
    print('\n'.join(disassemble(find_chunk(data, sys.argv[2]))))


if __name__ == '__main__':
    main()
