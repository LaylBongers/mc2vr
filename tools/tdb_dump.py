#!/usr/bin/env python3
"""Dump component tables from the template database (TDB) in a Mercenaries 2 `.wad`.

Usage:
  tdb_dump.py <wad> <exe> [--block REGEX] list                 components: name, instances, rows, fields
  tdb_dump.py <wad> <exe> [--block REGEX] dump <Component> [name-regex]
                                                             one line per template: name, field=value ...
  tdb_dump.py <wad> <exe> [--block REGEX] save <Component> <file.json>

<exe> supplies the strings used to name field hashes. The default block is `resident_P000_Q3`
(the `world` TDB). Format: docs/reverse_engineering/tdb_format.md.
"""
import argparse
import json
import re
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from wad_extract import Wad  # noqa: E402


def name_hash(s: bytes) -> int:
    """Fold-case FNV-1a with the engine's final mix (Lti_LazyNameHash)."""
    h = 0x811C9DC5
    for c in s:
        v = c | 0x20
        if v > 127:
            v -= 256
        h = ((h ^ (v & 0xFFFFFFFF)) * 0x01000193) & 0xFFFFFFFF
    return ((h ^ 0x2A) * 0x01000193) & 0xFFFFFFFF


def hash_names(exe_path):
    names = {}
    for m in re.finditer(rb"[\x20-\x7e]{2,80}", Path(exe_path).read_bytes()):
        names.setdefault(name_hash(m.group()), m.group().decode())
    return names


def block_files(data):
    """Block payload: u32 count, count x {name hash, type hash, 0, size}, then the files in order."""
    n = struct.unpack_from("<I", data, 0)[0]
    pos = 4 + 16 * n
    for k in range(n):
        nh, th, _, size = struct.unpack_from("<4I", data, 4 + 16 * k)
        yield nh, th, data[pos:pos + size]
        pos += size


def ucfx_chunks(f):
    """UCFX: header {magic, data base, 0, 0, entry count}, 20-byte entries
    {tag, offset from base, size, siblings left, child count}."""
    assert f[:4] == b"UCFX"
    base, _, _, n = struct.unpack_from("<4I", f, 4)
    ents = [struct.unpack_from("<4sIIII", f, 0x14 + 20 * i) for i in range(n)]
    out = []
    i = 0
    while i < n:
        tag, off, size, _, kids = ents[i]
        if kids:
            sub = {ents[i + 1 + k][0].decode(): f[base + ents[i + 1 + k][1]:][:ents[i + 1 + k][2]]
                   for k in range(kids)}
            out.append((tag.decode(), sub))
            i += 1 + kids
        else:
            out.append((tag.decode(), f[base + off:base + off + size]))
            i += 1
    return out


# schm field types -> struct format (8 = inline NUL-terminated string)
FMT = {1: "b", 2: "B", 3: "h", 4: "H", 5: "i", 6: "I", 7: "f", 9: "I"}


class Component:
    def __init__(self, sub, names):
        info = sub["info"]
        self.name = info.split(b"\0")[0].decode()
        self.hash, self.unk, self.rows, _ = struct.unpack_from("<4I", info, len(self.name) + 1)
        s = sub["schm"]
        nf, self.row_size = struct.unpack_from("<II", s)
        # field {type, name hash, 0, offset}; rows are stored in offset order
        self.fields = sorted((struct.unpack_from("<4I", s, 8 + 16 * k) for k in range(nf)),
                             key=lambda f: f[3])
        self.field_names = [names.get(f[1], f"{f[1]:#010x}") for f in self.fields]
        self.data = sub["data"]

    def table(self):
        """Template id -> row. Data: groups of {u32 n, n template ids, one row}."""
        d, p, out = self.data, 0, {}
        while p < len(d):
            n = struct.unpack_from("<I", d, p)[0]
            ids = struct.unpack_from(f"<{n}I", d, p + 4)
            p += 4 + 4 * n
            row, start = {}, p
            fixed = all(t != 8 for t, _, _, _ in self.fields)
            for (t, _, _, off), fname in zip(self.fields, self.field_names):
                if off >> 24:  # bitfield: width << 24 | bit << 16 | byte offset
                    word = struct.unpack_from("<I", d, start + (off & 0xffff))[0]
                    row[fname] = (word >> ((off >> 16) & 0xff)) & ((1 << (off >> 24)) - 1)
                    continue
                if fixed:
                    p = start + off
                if t == 10:  # vec3
                    row[fname] = struct.unpack_from("<3f", d, p)
                    p += 12
                elif t == 11:  # pose {pos3, serial, quat4} (PhysicalLink.position)
                    row[fname] = struct.unpack_from("<8f", d, p)
                    p += 32
                elif t == 8:
                    e = d.index(b"\0", p)
                    row[fname] = d[p:e].decode("latin-1")
                    p = e + 1
                else:
                    row[fname] = struct.unpack_from("<" + FMT[t], d, p)[0]
                    p += struct.calcsize(FMT[t])
            if fixed:
                p = start + self.row_size
            for i in ids:
                out[i] = row
        return out


def load_tdb(wad_path, exe_path, block_re):
    wad = Wad(wad_path)
    names = hash_names(exe_path)
    tdb_type = name_hash(b"TDB")
    pat = re.compile(block_re, re.I)
    comps = {}
    for i, p in enumerate(wad.paths):
        if not pat.search(p):
            continue
        for _, th, f in block_files(wad.block(i)):
            if th != tdb_type:
                continue
            for tag, sub in ucfx_chunks(f):
                if tag == "COMP":
                    c = Component(sub, names)
                    comps[c.name] = c
    return comps


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("wad")
    ap.add_argument("exe")
    ap.add_argument("--block", default=r"\\resident_P000_Q3\.block$")
    ap.add_argument("cmd", choices=["list", "dump", "save"])
    ap.add_argument("args", nargs="*")
    a = ap.parse_args()
    comps = load_tdb(a.wad, a.exe, a.block)
    if a.cmd == "list":
        for c in comps.values():
            print(f"{c.name:32s} unk {c.unk:5d} rows {c.rows:5d}  {', '.join(c.field_names)}")
        return
    # template names live in the world TDB's Name table; other TDBs (vehicle blocks) reuse its ids
    name_comps = comps if "Name" in comps else load_tdb(a.wad, a.exe, ap.get_default("block"))
    template_names = {i: r["NAME"] for i, r in name_comps["Name"].table().items()}
    table = comps[a.args[0]].table()
    rows = sorted(((template_names.get(i, f"{i:#010x}"), r) for i, r in table.items()),
                  key=lambda x: x[0])
    if a.cmd == "save":
        Path(a.args[1]).write_text(json.dumps(dict(rows), indent=1))
        return
    pat = re.compile(a.args[1] if len(a.args) > 1 else ".", re.I)
    for name, r in rows:
        if pat.search(name):
            vals = " ".join(f"{k}={v:.4g}" if isinstance(v, float)
                            else f"{k}=({','.join(f'{x:.3g}' for x in v)})" if isinstance(v, tuple)
                            else f"{k}={v}" for k, v in r.items())
            print(f"{name:40s} {vals}")


if __name__ == "__main__":
    main()
