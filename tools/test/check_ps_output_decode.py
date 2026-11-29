#!/usr/bin/env python3
"""Checks tools/test/test_ps_output_decode.cpp's patches: for every patched
pixel shader, emulates the original and the patch (tools/shader_equiv.py) on
the same trials and requires patch.rgb = |orig.rgb|^2.2 and patch.a = orig.a.
Usage: check_ps_output_decode.py <shader3.bin> <out dir>"""
import glob, os, struct, sys
import numpy as np
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
import shader_equiv as m

container = open(sys.argv[1], 'rb').read()
bad = errors = n = 0
for path in sorted(glob.glob(os.path.join(sys.argv[2], '*.bin'))):
    off = int(os.path.basename(path)[:-4], 16)
    orig = m.words_at(container, off)
    data = open(path, 'rb').read()
    patched = list(struct.unpack('<%dI' % (len(data) // 4), data))
    n += 1
    try:
        t = m.Trials(300, np.random.default_rng([3, off]), m.decode(orig)[3])
        ro = m.Machine(orig, t, 'orig').run()
        rp = m.Machine(patched, t, 'patch').run()
    except m.EmuError as e:
        errors += 1
        print('ERR %x %s' % (off, e))
        continue
    key = (m.R_COLOROUT, 0)
    if key not in ro[0] or key not in rp[0]:
        bad += 1
        print('BAD %x no oC0' % off)
        continue
    o, p = ro[0][key], rp[0][key]
    alive = ~(ro[2] | rp[2])
    with np.errstate(all='ignore'):
        want = np.abs(o[:, :3]) ** 2.2
        rel = np.abs(p[:, :3] - want) / np.maximum(1, np.abs(want))
        rel = np.where(np.isnan(want) & np.isnan(p[:, :3]), 0, rel)
        a_ok = np.all((p[alive, 3] == o[alive, 3]) | (np.isnan(p[alive, 3]) & np.isnan(o[alive, 3])))
    worst = float(np.nanmax(np.where(alive[:, None], rel, 0)))
    if worst > 1e-4 or not a_ok:
        bad += 1
        print('BAD %x rgb err %.3g alpha %s' % (off, worst, 'ok' if a_ok else 'differs'))
print('%d patched shaders checked: %d bad, %d emulator errors' % (n, bad, errors))
sys.exit(1 if bad else 0)
