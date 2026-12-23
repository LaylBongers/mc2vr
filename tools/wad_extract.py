#!/usr/bin/env python3
"""Read Mercenaries 2 `.wad` containers (Pandemic "FFCS").

Usage:
  wad_extract.py <wad> list [regex]          block index, sectors, path
  wad_extract.py <wad> extract <regex> <dir> decompressed blocks -> <dir>/<name>.bin

Format: docs/reverse_engineering/wad_format.md.
"""
import re
import struct
import sys
import zlib
from pathlib import Path

SECTOR = 0x8000


class Wad:
    def __init__(self, path):
        self.f = open(path, "rb")
        magic, ver, n = struct.unpack("<4sII", self.f.read(12))
        assert magic == b"FFCS", magic
        self.chunks = {}
        # The header word 7 isn't the chunk count: 5 tagged entries, then a 0x90-byte blob.
        while True:
            tag, off, cnt = struct.unpack("<4sII", self.f.read(12))
            if not tag.isalpha():
                break
            self.chunks[tag.decode()] = (off, cnt)
        off, cnt = self.chunks["INDX"]
        self.f.seek(off)
        self.index = [struct.unpack("<3I", self.f.read(12)) for _ in range(cnt)]
        off, cnt = self.chunks["PTHS"]
        self.f.seek(off)
        raw = self.f.read(cnt * 260)
        self.paths = [p.decode("latin-1") for p in raw.split(b"\0")[:cnt]]
        assert len(self.paths) == len(self.index)

    def block_raw(self, i):
        sector, _, flags = self.index[i]
        self.f.seek(sector * SECTOR)
        return self.f.read((flags & 0xFFFF) * SECTOR)

    def block(self, i):
        """Concatenated payload of the block's segs streams."""
        raw = self.block_raw(i)
        out = bytearray()
        pos = 0
        while pos + 12 <= len(raw) and raw[pos:pos + 4] == b"sges":
            ver, nseg, full, ztotal = struct.unpack_from("<HHII", raw, pos + 4)
            body = bytearray()
            end = pos + 16 + 8 * nseg
            for s in range(nseg):
                zsize, size, soff = struct.unpack_from("<HHI", raw, pos + 16 + 8 * s)
                zsize = zsize or 0x10000
                size = size or 0x10000
                start = pos + (soff & ~1)
                if soff & 1:
                    body += zlib.decompress(raw[start:start + zsize], -15)
                    end = max(end, start + zsize)
                else:
                    body += raw[start:start + size]
                    end = max(end, start + size)
            assert len(body) == full, (i, pos, len(body), full)
            out += body
            # skip padding to the next stream
            nxt = raw.find(b"sges", end)
            if nxt < 0:
                break
            pos = nxt
        return bytes(out)


def main():
    wad = Wad(sys.argv[1])
    cmd = sys.argv[2]
    pat = re.compile(sys.argv[3] if len(sys.argv) > 3 else ".", re.I)
    hits = [i for i, p in enumerate(wad.paths) if pat.search(p)]
    if cmd == "list":
        for i in hits:
            s, b, fl = wad.index[i]
            print(f"{i:6d} sec {s:#8x} n {fl & 0xffff:4d} b {b:#010x} fl {fl:#010x} {wad.paths[i]}")
    elif cmd == "extract":
        out = Path(sys.argv[4])
        out.mkdir(parents=True, exist_ok=True)
        for i in hits:
            name = wad.paths[i].replace("\\", "/").rsplit("/", 1)[-1]
            data = wad.block(i)
            (out / (name + ".bin")).write_bytes(data)
            print(f"{i:6d} {len(data):9d} {name}")


if __name__ == "__main__":
    main()
