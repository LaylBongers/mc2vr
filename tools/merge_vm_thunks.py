#!/usr/bin/env python3
"""Merge live thunk-slot observations into docs/reverse_engineering/data/vm_thunks_runtime.csv.

SecuROM patches `jmp [slot]` slots lazily, on first use
(docs/reverse_engineering/vm_thunk_patches.md), so one run only resolves the
slots whose code ran. This tool accumulates runs: a slot patched in any run
keeps its runtime target; an unpatched observation never overrides a patched
one. Conflicting patched targets are reported and the newer one is kept.

Sources (any number, in order):
  *.csv   a carrier vm_thunks.csv (debug_vm_dump; columns as the docs CSV,
          optional first_patched_frame)
  *.log   a carrier log: `vmdump: thunk ... patched` / `weapons: thunk ...
          changed` / `weapons: slot thunk ...` lines

Usage: merge_vm_thunks.py --label "2026-12-22 gameplay" SOURCE... [--csv PATH]
"""
import argparse
import csv
import re
import sys
from pathlib import Path

DEFAULT_CSV = Path(__file__).resolve().parent.parent / "docs/reverse_engineering/data/vm_thunks_runtime.csv"
FIELDS = ["thunk", "slot", "file_target", "runtime_target", "file_region", "runtime_region", "patched", "aligned16",
          "observed"]

TEXT = (0x00401000, 0x00B04FFF)
SECUROM = (0x01A48000, 0x03771F0F)


def region(v):
    if TEXT[0] <= v <= TEXT[1]:
        return "text"
    if SECUROM[0] <= v <= SECUROM[1]:
        return "securom"
    return "other"


def hx(v):
    return f"{v:08X}"


def load_docs(path):
    rows = {}
    with open(path, newline="") as f:
        for r in csv.DictReader(f):
            r.setdefault("observed", "")
            if not r["observed"]:
                r["observed"] = "2026-10-03 startup"
            rows[int(r["thunk"], 16)] = r
    return rows


# (thunk, slot, file_target or None, runtime_target)
def obs_from_csv(path):
    with open(path, newline="") as f:
        for r in csv.DictReader(f):
            yield (int(r["thunk"], 16), int(r["slot"], 16), int(r["file_target"], 16), int(r["runtime_target"], 16))


RE_CHANGED = re.compile(r"thunk ([0-9A-F]{8}) slot ([0-9A-F]{8}) changed: [0-9A-F]{8} -> ([0-9A-F]{8}) \(\w+\) file ([0-9A-F]{8})")
RE_SLOT = re.compile(r"slot thunk ([0-9A-F]{8}) slot ([0-9A-F]{8}) .*?: runtime ([0-9A-F]{8}) \(\w+\) file ([0-9A-F]{8})")


def obs_from_log(path):
    with open(path, errors="replace") as f:
        for line in f:
            m = RE_CHANGED.search(line) or RE_SLOT.search(line)
            if m:
                t, s, a, b = (int(x, 16) for x in m.groups())
                # RE_CHANGED: (thunk, slot, runtime, file); RE_SLOT: same order
                yield (t, s, b, a)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("sources", nargs="+")
    ap.add_argument("--label", required=True, help="observed label for newly resolved slots, e.g. '2026-12-22 gameplay'")
    ap.add_argument("--csv", default=str(DEFAULT_CSV))
    a = ap.parse_args()

    rows = load_docs(a.csv)
    added = updated = conflicts = 0
    for src in a.sources:
        gen = obs_from_csv(src) if src.endswith(".csv") else obs_from_log(src)
        for thunk, slot, file_t, run_t in gen:
            if run_t == file_t:
                continue  # unpatched in this observation: never overrides
            r = rows.get(thunk)
            if r is None:
                r = {"thunk": hx(thunk), "slot": hx(slot), "file_target": hx(file_t), "file_region": region(file_t),
                     "aligned16": "1" if thunk & 0xF == 0 else "0"}
                rows[thunk] = r
                added += 1
            elif int(r["slot"], 16) != slot:
                print(f"skip {hx(thunk)}: slot {hx(slot)} != docs {r['slot']}", file=sys.stderr)
                continue
            if r.get("patched") == "1" and int(r["runtime_target"], 16) != run_t:
                conflicts += 1
                print(f"conflict {hx(thunk)}: docs {r['runtime_target']} ({r['observed']}) vs {hx(run_t)} ({a.label}); "
                      f"keeping the newer", file=sys.stderr)
            elif r.get("patched") == "1":
                continue
            r.update({"runtime_target": hx(run_t), "runtime_region": region(run_t), "patched": "1", "observed": a.label})
            updated += 1

    with open(a.csv, "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=FIELDS, lineterminator="\n")
        w.writeheader()
        for k in sorted(rows):
            w.writerow({fld: rows[k].get(fld, "") for fld in FIELDS})
    patched = sum(1 for r in rows.values() if r.get("patched") == "1")
    to_text = sum(1 for r in rows.values() if r.get("patched") == "1" and r.get("runtime_region") == "text")
    print(f"{a.csv}: {len(rows)} thunks, {patched} patched ({to_text} into .text); this merge: {updated} updated, "
          f"{added} new, {conflicts} conflicts")


if __name__ == "__main__":
    main()
