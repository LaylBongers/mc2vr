# Ghidra (PyGhidra) script: exports every function of the current program as
# "start\tend\tname" (hex VAs, end exclusive = the body's max address + 1),
# sorted by start, for debug_trace's CPU samples (docs/profiling.md): the
# carrier names sampled addresses from it. Run against /Mercenaries2.exe
# through ReVa's run-script, passing this file's source as inline code with an
# absolute OUT prepended (ReVa runs script files only from Ghidra's script
# directories); rerun when the Ghidra project gains names. Output: the repo's
# data/symbols/mercenaries2_functions.tsv, deployed by launch.sh next to the
# carrier.
import os

OUT = globals().get("OUT", "data/symbols/mercenaries2_functions.tsv")

rows = []
fm = currentProgram.getFunctionManager()
for f in fm.getFunctions(True):
    if monitor.isCancelled():
        break
    body = f.getBody()
    start = f.getEntryPoint().getOffset()
    end = body.getMaxAddress().getOffset() + 1 if not body.isEmpty() else start + 1
    name = f.getName(True).replace("\t", " ").replace("\n", " ")  # with namespace
    rows.append((start, end, name))
rows.sort()
d = os.path.dirname(OUT)
if not os.path.isdir(d):
    os.makedirs(d)
with open(OUT, "w") as fp:
    for s, e, n in rows:
        fp.write("%08x\t%08x\t%s\n" % (s, e, n))
print("wrote %d functions to %s" % (len(rows), OUT))
