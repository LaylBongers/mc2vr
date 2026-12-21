#!/usr/bin/env python3
"""Numerical equivalence check of reimplemented pixel shaders against the
originals (docs/shaders.md). shader_iface.py checks the interface; this
checks the math.

For each registry row with a classic build (src/carrier/hooks/shader_reimpl.cpp),
emulates the ORIGINAL (container at the registry's offset) and OURS (the
classic build's generated header) as ps_3_0 on N random trials and compares
the outputs (oC0..oC3, oDepth):
|a-b| <= tol * max(1, |a|, |b|), both NaN equal, same-signed infinities equal.

Per trial, identical for both shaders:
  - inputs by semantic (dcl usage/index, not v#): uniform [-1,1], each float4
    folded to [0,1] with probability 1/2 (colors always [0,1]); vPos random
    pixel coordinates, vFace +-1;
  - c0..c223 likewise; on half the trials pointLights/spotLights (by CTAB
    name) get plausible values (PLAUSIBLE), else unphysical ranges make the
    lights inf and the final clamps hide them; i0..i15 small ints, b0..b15
    random bools (so all light-count branches get covered); Waves (PgWaterFP*)
    footprint scales enlarged on 3/4 of the trials so the wave branches run;
    def/defi/defb override them;
  - dsx/dsy (screen-space derivatives): a fixed affine function of the
    operand, the same for both shaders;
  - samplers are mocks looked up by CTAB name: the sun shadow map
    (globalDirLightShadowMap) returns one constant depth for every texel
    (per trial: +1e9 lit, -1e9 shadowed, or uniform [-2,2]), so a 1-tap and a
    9-tap lookup must agree; any other sampler returns per channel
    0.5 + 0.5 sin(dot(coord, k) + phase), k and phase seeded by the name
    (coord: the projected uv for texldp, xy for 2D, the normalized direction
    for cubes).
    Consequence: the shadow-map uv (cascade u/v rows, tap offsets, the
    9-tap's bilinear weights) is NOT checked; the cascade choice and the
    compared depth are (via the random-depth trials).
    Except where the ORIGINAL already takes the 9-tap filter (>= 9 taps of
    globalDirLightShadowMap, e.g. the PgDiff* families) and ours must match
    it tap for tap: there the random-depth trials add per-texel noise in
    [-1,1] (a hash of the point-sampled texel of the stock 1024x4096 atlas),
    so the uv side is checked too;
PgBillboardTreeFP's gNormalmap trial texels are valid under both its decodes
(billboard_normal_texel; ours reads the two-channel encoding, the original
xyz). Originals reading normalMap are first corrected in memory (fix_normal_z): their
normal-map z slip, sqrt(|1 - x^2 - 2y|), becomes saturate'd 1 - x^2 - y^2 under
the sqrt, as ours reconstruct it (reimpl/shaders/normal_map.hlsli). Marked
"[normal z fixed]"; with --self the check compares the corrected original
with itself. Likewise the PgDiff and PgFastFP originals' clamp of the direct
light to 1 is dropped (fix_direct_clamp), marked "[direct unclamped: N]"
with N the saturating writes stripped. And the bloom chain's packing is
dropped (BLOOM_CHAIN), marked "[bloom linear]". The originals' final colour
clamp of 30000 becomes the Xbox's 32 (fix_output_clamp, "[out 32]"), and the
eye adaptation's output saturate is dropped (fix_output_saturate,
"[output unsaturated]").
Trials run as SIMD lanes (numpy, float64), with per-lane masks for
if/else/loops/break/predication, as a GPU would.

Usage: shader_equiv.py <container shader3.bin> [registry.cpp] [generated dir]
           [--trials N] [--seed S] [--tol T] [--only <hash|symbol>]
           [--self]             compare each original with itself (self-test)
           [--shadow lit]       shadow map fully lit or fully shadowed per trial
                                (for deliberate changes to the cascade lookup,
                                e.g. the blend band: everything else compared)
           [--derivs zero]      screen-space derivatives 0 (e.g. the shadow
                                footprint-adaptive PCF reduces to the game's tent)
           [--perturb neg|def[:K]]  alter OURS in memory to show a difference
                                is caught: neg = negate src0 of the last
                                instruction writing oC0; def[:K] = add 0.01 to
                                the K-th (default first) def constant
           [--modern-finite]    instead, for the rows with a modern build
                                (the registry's second symbol, <name>_modern;
                                shading=modern, the linear pipeline):
                                emulate the original and the modern one on the
                                same trials and report the fraction of trials
                                where the original's outputs are all finite but
                                the modern's aren't. Run with NaN propagating
                                through max/min/_sat (a NaN in the colour would
                                otherwise come out of the final clamps as a
                                black pixel, a defect the plain semantics hide).
                                Also the modern/classic mean output luminance
                                ratio (oC0.rgb, Rec.601 weights), per entry and
                                per family, from a second run with the plain
                                semantics and the atmosphere neutral (the
                                family's extinction 1 and inscatter 0, which
                                would otherwise dominate: TEXCOORD4/5 for
                                PgDiff, terrain and PgFastFP, ATMOSPHERE for the
                                others), over the trials
                                where both are finite and below the 30000
                                clamp: a rough calibration aid only (the
                                materials and lights are random). cameraPos
                                (c92) is a random constant like any other, also
                                for the kAddsCameraPos entries whose
                                original lacks it (the game uploads it by name).
Exit 1 if any entry differs (--modern-finite: any modern-only non-finite
trial), 2 on usage/emulation errors.
"""

import os
import struct
import sys
import time

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from shader_iface import ROOT, classic_entries, fnv1a, load_generated, modern_entries, parse_ctab, projected_vs, reg_type, words_at  # noqa: E402
from shader_disasm import OPS  # noqa: E402

SHADOW_SAMPLER = "globalDirLightShadowMap"
DERIVS_ZERO = False  # --derivs zero
NUM_C, NUM_I, NUM_B = 224, 16, 16  # random float constants: ps_3_0's 224
NUM_C_VS = 256  # vs_3_0's; the registers past NUM_C are 0 (the depth flag, c255)
R_OUTPUT = 6    # vs_3_0's o# registers
VS_VERSION = 0xFFFE0300
VS_DEPTH_FLAG = 255  # reimpl/shaders/screen_depth.hlsli: mc2vrReversedDepth
USAGE_POSITION = 0

# Register types (D3DSHADER_PARAM_REGISTER_TYPE).
R_TEMP, R_INPUT, R_CONST, R_ADDR, R_CONSTINT, R_COLOROUT, R_DEPTHOUT = 0, 1, 2, 3, 7, 8, 9
R_SAMPLER, R_CONSTBOOL, R_LOOP, R_MISC, R_PRED = 10, 14, 15, 17, 19
USAGE_COLOR = 10
# D3DSPSM_*: 0 none, 1 neg, 2 bias, 3 biasneg, 4 sign(bx2), 5 signneg, 6 comp,
# 7 x2, 8 x2neg, 9 dz, 10 dw, 11 abs, 12 absneg, 13 not.
SRC_MOD_NAMES = {2: "bias", 3: "-bias", 4: "bx2", 5: "-bx2", 6: "comp", 7: "x2", 8: "-x2", 9: "dz", 10: "dw"}
NO_DST = {"if", "ifc", "else", "endif", "rep", "endrep", "loop", "endloop", "break", "breakc", "breakp",
          "call", "callnz", "label", "ret", "nop"}


class EmuError(Exception):
    pass


class Instr:
    __slots__ = ("op", "name", "ctrl", "pred", "dst", "srcs", "predsrc", "raw", "index", "pos")


def decode(words):
    """Token stream -> (instructions, defs, dcls, ctab). Operands are
    (token, relative-address token or None)."""
    if words[0] not in (0xFFFF0300, VS_VERSION):
        raise EmuError("not ps_3_0 / vs_3_0 (version token %08x)" % words[0])
    prog, defs, dcls, ctab = [], [], [], None
    i = 1
    while i < len(words):
        t = words[i]
        op = t & 0xFFFF
        if t == 0x0000FFFF:
            break
        if op == 0xFFFE:
            n = (t >> 16) & 0x7FFF
            if ctab is None:
                ctab = parse_ctab(words, i)
            i += 1 + n
            continue
        n = (t >> 24) & 0xF
        args = words[i + 1:i + 1 + n]
        name = OPS.get(op)
        if name is None:
            raise EmuError("unknown opcode %d at token %d" % (op, i))
        if name == "dcl":
            dcls.append((args[0], args[1]))
        elif name in ("def", "defi", "defb"):
            defs.append((name, args[0], list(args[1:])))
        else:
            ops, k = [], 0
            while k < len(args):
                tok, rel = args[k], None
                if tok & (1 << 13):
                    rel = args[k + 1]
                    k += 1
                ops.append((tok, rel))
                k += 1
            ins = Instr()
            ins.op, ins.name, ins.ctrl, ins.raw = op, name, (t >> 16) & 0xFF, t
            ins.pred = bool(t & (1 << 28))
            has_dst = name not in NO_DST
            ins.predsrc = None
            if ins.pred:
                ins.predsrc = ops.pop(1 if has_dst else 0)
            ins.dst = ops[0] if has_dst else None
            ins.srcs = ops[1:] if has_dst else ops
            ins.index = len(prog)
            ins.pos = i  # the instruction token's word index
            prog.append(ins)
        i += 1 + n
    return prog, defs, dcls, ctab or {}


def match_blocks(prog):
    """if/else/endif and loop/endloop pairing: index -> partner index."""
    match, stack = {}, []
    for ins in prog:
        if ins.name in ("if", "ifc", "rep", "loop"):
            stack.append(ins.index)
        elif ins.name == "else":
            match[stack[-1]] = ins.index
            stack[-1] = ins.index
        elif ins.name in ("endif", "endrep", "endloop"):
            match[stack.pop()] = ins.index
    if stack:
        raise EmuError("unbalanced flow control")
    return match


def sampler_names(ctab):
    return {reg + k: (name if count <= 1 else "%s[%d]" % (name, k))
            for name, (rset, reg, count) in ctab.items() if rset == "s" for k in range(max(count, 1))}


def mock_params(name):
    rng = np.random.default_rng(fnv1a(name.encode()))
    k = rng.uniform(1.0, 5.0, (4, 3)) * rng.choice([-1.0, 1.0], (4, 3))
    return k, rng.uniform(0, 2 * np.pi, 4)


SHADOW_ATLAS = (1024, 4096)  # stock atlas size (shader_iface.py checks the stock-size bytecode)


def shadow_texel_noise(coord):
    """[-1,1] per point-sampled atlas texel of the (projected) uv."""
    with np.errstate(all="ignore"):
        ix = np.floor(coord[:, 0] * SHADOW_ATLAS[0])
        iy = np.floor(coord[:, 1] * SHADOW_ATLAS[1])
    ok = np.isfinite(ix) & np.isfinite(iy) & (np.abs(ix) < 2**40) & (np.abs(iy) < 2**40)
    ix = np.where(ok, ix, 0).astype(np.int64)
    iy = np.where(ok, iy, 0).astype(np.int64)
    h = (ix * 73856093) ^ (iy * 19349663)
    h = (h ^ (h >> 13)) * 1274126177
    return np.where(ok, ((h >> 8) & 0xFFFF) / 32767.5 - 1.0, 0.0)


def shadow_taps(words):
    """Texture lookups of the sun shadow map in a shader."""
    prog, _, _, ctab = decode(words)
    if not ctab or SHADOW_SAMPLER not in ctab:
        return 0
    reg = ctab[SHADOW_SAMPLER][1]
    return sum(1 for ins in prog if ins.name in ("texld", "texldl", "texldd")
               and (ins.srcs[1][0] & 0x7FF) == reg)


class Trials:
    """Per-trial inputs, shared by both shaders."""

    def __init__(self, n, rng, ctab=None):
        self.n = n
        self.rng = rng
        self.c = np.concatenate([self.mixed((n, NUM_C, 4)), np.zeros((n, NUM_C_VS - NUM_C, 4))], 1)
        self.plausible = rng.random(n) < 0.5
        for name, (rset, reg, count) in (ctab or {}).items():
            if rset == "c" and name in PLAUSIBLE:
                PLAUSIBLE[name](self, reg, count)
        self.i = rng.integers(-4, 9, (n, NUM_I, 4))
        self.b = rng.random((n, NUM_B)) < 0.5
        mode = rng.integers(0, 4, n)
        self.shadow = np.where(mode == 0, 1e9, np.where(mode == 1, -1e9, rng.uniform(-2, 2, n)))
        self.shadow_texels = False  # per-texel noise on the random-depth trials (9-tap originals)
        self.vpos = np.stack([rng.uniform(0, 2048, n), rng.uniform(0, 2048, n), np.zeros(n), np.zeros(n)], 1)
        self.vface = rng.choice([-1.0, 1.0], n)
        self.inputs = {}
        # The bloom chain's HDR values (bloom_chain): a per-trial scale, from
        # its own generator so the other entries' trials stay as they were.
        self.bloom_scale = np.random.default_rng(fnv1a(b"bloom")).choice(BLOOM_SCALES, n)

    def waves(self, reg, count):
        """Waves (PgWaterFP*): two sets of rows [0..5], [6..11]; [3]/[9] scale
        the pixel footprint the wave fade is computed from. The fade is
        non-zero only when |Waves[3 or 9] * input| > 1, which [-1,1] values
        never reach: on 3/4 of the trials scale them up so the wave branches
        run."""
        big = self.rng.random(self.n) < 0.75
        for k in (3, 9):
            if k < count:
                self.c[big, reg + k] *= 8

    def spot_lights(self, reg, count):
        """spotLights (lights.hlsli): position (w cone min), direction (w cone
        max), colour, (near, exponent, far, cone scale). Fully random values
        mostly give 0^-e = inf ranges that the final clamp then hides, so on
        the plausible half of the trials: near < far, exponent > 0, min < max."""
        n, rng, lanes = self.n, self.rng, self.plausible
        for k in range(count // 4):
            r = reg + 4 * k
            if r + 3 >= NUM_C:
                break
            lo, hi = np.sort(rng.uniform(-1, 1, (2, n)), 0)
            near = rng.uniform(0, 1, n)
            s3 = np.stack([near, rng.uniform(0.25, 4, n), near + rng.uniform(0.5, 3, n),
                           rng.uniform(0.5, 4, n)], 1)
            d = rng.normal(size=(n, 3))
            d /= np.linalg.norm(d, axis=1, keepdims=True)
            self.c[lanes, r, 3] = lo[lanes]
            self.c[lanes, r + 1, :3] = d[lanes]
            self.c[lanes, r + 1, 3] = hi[lanes]
            self.c[lanes, r + 2] = np.abs(self.c[lanes, r + 2])
            self.c[lanes, r + 3] = s3[lanes]

    def point_lights(self, reg, count):
        """pointLights: position, colour, attenuation saturate(dist*x + z):
        on the plausible half, a positive colour and a falloff (x < 0 < z)."""
        n, rng, lanes = self.n, self.rng, self.plausible
        for k in range(count // 3):
            r = reg + 3 * k
            if r + 2 >= NUM_C:
                break
            self.c[lanes, r + 1] = np.abs(self.c[lanes, r + 1])
            self.c[lanes, r + 2, 0] = -rng.uniform(0.2, 2, n)[lanes]
            self.c[lanes, r + 2, 2] = rng.uniform(0.5, 2, n)[lanes]

    def mixed(self, shape):
        """Uniform [-1,1]; each register (float4) of each trial is folded to
        [0,1] with probability 1/2, so all-positive colours, materials and
        lights (the common case) and sign mixes both occur."""
        v = self.rng.uniform(-1, 1, shape)
        fold = self.rng.random(shape[:-1] + (1,)) < 0.5
        return np.where(fold, np.abs(v), v)

    def semantic(self, usage, index):
        key = (usage, index)
        if key not in self.inputs:
            v = self.mixed((self.n, 4))
            self.inputs[key] = np.abs(v) if usage == USAGE_COLOR else v
        return self.inputs[key]

    def summary(self, lane):
        bs = [k for k in range(NUM_B) if self.b[lane, k]]
        sd = self.shadow[lane]
        return "bools set %s, %s constants, shadow depth %s" % (
            " ".join("b%d" % k for k in bs) or "none", "plausible" if self.plausible[lane] else "random",
            {1e9: "+1e9 (lit)", -1e9: "-1e9 (shadowed)"}.get(sd, "%.4g" % sd))


# Constant arrays (CTAB name) that get plausible values on half the trials.
PLAUSIBLE = {"spotLights": Trials.spot_lights, "pointLights": Trials.point_lights, "Waves": Trials.waves}


def f32(u):
    return struct.unpack("<f", struct.pack("<I", u))[0]


def i32(u):
    return struct.unpack("<i", struct.pack("<I", u))[0]


SWZ = [[(sw >> (2 * k)) & 3 for k in range(4)] for sw in range(256)]
COMPARE = {1: np.greater, 2: np.equal, 3: np.greater_equal, 4: np.less, 5: np.not_equal, 6: np.less_equal}


class Machine:
    def __init__(self, words, trials, label, strict_nan=False):
        self.label = label
        self.strict_nan = strict_nan  # max/min/_sat propagate NaN (--modern-finite)
        self.prog, defs, dcls, self.ctab = decode(words)
        self.match = match_blocks(self.prog)
        self.t = trials
        n = trials.n
        self.n = n
        self.c = trials.c.copy()
        self.i = trials.i.copy()
        self.b = trials.b.copy()
        for kind, dtok, vals in defs:
            r = dtok & 0x7FF
            if kind == "def":
                self.c[:, r] = [f32(v) for v in vals]
            elif kind == "defi":
                self.i[:, r] = [i32(v) for v in vals]
            else:
                self.b[:, r] = bool(vals[0])
        self.v = {}
        self.out_sem = {}  # vs_3_0: o# -> (usage, index)
        self.samplers = {}
        snames = sampler_names(self.ctab)
        for usage, dtok in dcls:
            rt, r = reg_type(dtok), dtok & 0x7FF
            if rt == R_INPUT:
                self.v[r] = trials.semantic(usage & 0x1F, (usage >> 16) & 0xF)
            elif rt == R_SAMPLER:
                name = snames.get(r)
                if name is None:
                    raise EmuError("%s: sampler s%d has no CTAB name" % (label, r))
                self.samplers[r] = (name, (usage >> 27) & 0xF, mock_params(name))
            elif rt == R_MISC:
                pass
            elif rt == R_OUTPUT and words[0] == VS_VERSION:
                self.out_sem[r] = (usage & 0x1F, (usage >> 16) & 0xF)
            else:
                raise EmuError("%s: dcl of register type %d" % (label, rt))
        self.r = {}
        self.out = {}        # (type, num) -> (n,4)
        self.written = {}    # (type, num) -> 4-bit component mask
        self.p = np.zeros((n, 4), bool)
        self.aL = np.zeros(n, np.int64)
        self.killed = np.zeros(n, bool)
        self.active = np.ones(n, bool)
        self.bloom_packed = frozenset()  # samplers holding bloom-chain values (bloom_chain)
        self.bloom_pack = False          # ... packed, as the original reads them

    # ---- operands -------------------------------------------------------
    def fail(self, ins, what):
        raise EmuError("%s: instruction %d (%s): %s" % (self.label, ins.index, ins.name, what))

    def rel_offset(self, ins, rel):
        rt = reg_type(rel)
        if rt == R_LOOP:
            return self.aL
        if rt == R_ADDR:
            self.fail(ins, "a0 relative addressing (not in ps_3_0)")
        self.fail(ins, "relative address register type %d" % rt)

    def fetch(self, ins, tok, rel):
        """Raw (n,4) value of a source register, before swizzle/modifier."""
        rt, r = reg_type(tok), tok & 0x7FF
        n = self.n
        if rt == R_TEMP:
            return self.r.get(r, np.zeros((n, 4)))
        if rt == R_CONST:
            if rel is None:
                return self.c[:, r]
            idx = np.clip(r + self.rel_offset(ins, rel), 0, NUM_C - 1)
            return self.c[np.arange(n), idx]
        if rt == R_INPUT:
            if rel is not None:
                self.fail(ins, "relative input addressing")
            if r not in self.v:
                self.fail(ins, "read of undeclared v%d" % r)
            return self.v[r]
        if rt == R_CONSTINT:
            return self.i[:, r].astype(np.float64)
        if rt == R_CONSTBOOL:
            return np.repeat(self.b[:, r:r + 1], 4, 1)
        if rt == R_PRED:
            return self.p
        if rt == R_LOOP:
            return np.repeat(self.aL[:, None].astype(np.float64), 4, 1)
        if rt == R_MISC:
            if r == 0:
                return self.t.vpos
            if r == 1:
                return np.repeat(self.t.vface[:, None], 4, 1)
        self.fail(ins, "unsupported source register type %d" % rt)

    def src(self, ins, k):
        tok, rel = ins.srcs[k]
        val = self.fetch(ins, tok, rel)
        sw = (tok >> 16) & 0xFF
        if sw != 0xE4:
            val = val[:, SWZ[sw]]
        mod = (tok >> 24) & 0xF
        if mod == 0:
            return val
        if mod == 1:
            return -val
        if mod == 11:
            return np.abs(val)
        if mod == 12:
            return -np.abs(val)
        if mod == 13:
            return ~val
        self.fail(ins, "source modifier %s" % SRC_MOD_NAMES.get(mod, mod))

    def scalar(self, ins, k):
        return self.src(ins, k)[:, 0]

    def pred_mask(self, ins):
        tok, _ = ins.predsrc
        v = self.p[:, SWZ[(tok >> 16) & 0xFF]]
        mod = (tok >> 24) & 0xF
        if mod == 13:
            v = ~v
        elif mod:
            self.fail(ins, "predicate modifier %d" % mod)
        return v

    def write(self, ins, val):
        tok, rel = ins.dst
        if rel is not None:
            self.fail(ins, "relative destination addressing")
        rt, r = reg_type(tok), tok & 0x7FF
        wm = (tok >> 16) & 0xF
        if (tok >> 20) & 1:  # _sat (NaN -> 0; strict: NaN stays)
            val = np.clip(val, 0.0, 1.0) if self.strict_nan else np.where(np.isnan(val), 0.0, np.clip(val, 0.0, 1.0))
        if val.ndim == 1:
            val = np.repeat(val[:, None], 4, 1)
        comps = np.array([(wm >> k) & 1 for k in range(4)], bool)
        m = self.active[:, None] & comps[None, :]
        if ins.pred:
            m = m & self.pred_mask(ins)
        if rt == R_TEMP:
            old = self.r.get(r, np.zeros((self.n, 4)))
            self.r[r] = np.where(m, val, old)
        elif rt in (R_COLOROUT, R_DEPTHOUT):
            key = (rt, r)
            if rt == R_DEPTHOUT:
                comps = np.array([True, False, False, False])
                m = m & comps[None, :]
            old = self.out.get(key, np.zeros((self.n, 4)))
            self.out[key] = np.where(m, val, old)
            self.written[key] = self.written.get(key, 0) | int(sum(int(c) << k for k, c in enumerate(comps)))
        elif rt == R_OUTPUT:
            if r not in self.out_sem:
                self.fail(ins, "write to undeclared o%d" % r)
            key = (rt, self.out_sem[r])  # by semantic: the compilers allocate o# differently
            old = self.out.get(key, np.zeros((self.n, 4)))
            self.out[key] = np.where(m, val, old)
            self.written[key] = self.written.get(key, 0) | int(sum(int(c) << k for k, c in enumerate(comps)))
        elif rt == R_PRED:
            self.p = np.where(m, val.astype(bool), self.p)
        else:
            self.fail(ins, "unsupported destination register type %d" % rt)

    # ---- samplers -------------------------------------------------------
    def sample(self, ins, coord, stok):
        if reg_type(stok) != R_SAMPLER:
            self.fail(ins, "texld without a sampler operand")
        s = stok & 0x7FF
        if s not in self.samplers:
            self.fail(ins, "undeclared sampler s%d" % s)
        name, stype, (k, phase) = self.samplers[s]
        if name == SHADOW_SAMPLER:
            depth = self.t.shadow
            if self.t.shadow_texels:
                depth = np.where(np.abs(depth) < 1e9, depth + shadow_texel_noise(coord), depth)
            out = np.repeat(depth[:, None], 4, 1)
        else:
            if stype == 2:
                x = coord[:, :2]
                kk = k[:, :2]
            elif stype == 3:
                x = coord[:, :3] / np.linalg.norm(coord[:, :3], axis=1, keepdims=True)
                kk = k
            elif stype in (1, 4):
                x = coord[:, :3] if stype == 4 else coord[:, :1]
                kk = k[:, :x.shape[1]]
            else:
                self.fail(ins, "sampler type %d" % stype)
            out = 0.5 + 0.5 * np.sin(x @ kk.T + phase[None, :])
            if name == BILLBOARD_NORMAL_SAMPLER:
                out = billboard_normal_texel(out)
            if name in self.bloom_packed:
                out = out * out * self.t.bloom_scale[:, None]
                if self.bloom_pack:
                    out = bloom_pack(out)
        sw = (stok >> 16) & 0xFF
        return out[:, SWZ[sw]] if sw != 0xE4 else out

    # ---- execution ------------------------------------------------------
    def run(self):
        prog, match = self.prog, self.match
        stack = []
        pc = 0
        steps = 0
        with np.errstate(all="ignore"):
            while pc < len(prog):
                steps += 1
                if steps > 2_000_000:
                    raise EmuError("%s: runaway execution" % self.label)
                ins = prog[pc]
                name = ins.name
                nxt = pc + 1
                if name == "if":
                    tok = ins.srcs[0][0]
                    rt = reg_type(tok)
                    if rt not in (R_CONSTBOOL, R_PRED):
                        self.fail(ins, "if on register type %d" % rt)
                    cond = self.src(ins, 0)[:, 0].astype(bool)
                    stack.append(["if", self.active, cond])
                    self.active = self.active & cond
                    if not self.active.any():
                        nxt = match[pc]
                elif name == "ifc":
                    cond = COMPARE[ins.ctrl & 7](self.scalar(ins, 0), self.scalar(ins, 1))
                    stack.append(["if", self.active, cond])
                    self.active = self.active & cond
                    if not self.active.any():
                        nxt = match[pc]
                elif name == "else":
                    f = stack[-1]
                    self.active = f[1] & ~f[2]
                    if not self.active.any():
                        nxt = match[pc]
                elif name == "endif":
                    self.active = stack.pop()[1]
                elif name in ("rep", "loop"):
                    itok = ins.srcs[0 if name == "rep" else 1][0]
                    if reg_type(itok) != R_CONSTINT:
                        self.fail(ins, "loop counter register type %d" % reg_type(itok))
                    ireg = self.i[:, itok & 0x7FF]
                    count = np.clip(ireg[:, 0], 0, 255)
                    frame = ["loop", pc, self.active, 0, count, ireg[:, 2], self.aL.copy(),
                             np.zeros(self.n, bool)]
                    if name == "loop":
                        self.aL = np.where(self.active, ireg[:, 1], self.aL)
                    self.active = self.active & (count > 0)
                    if self.active.any():
                        stack.append(frame)
                    else:
                        self.active = frame[2]
                        self.aL = frame[6]
                        nxt = match[pc] + 1
                elif name in ("endrep", "endloop"):
                    f = stack[-1]
                    f[3] += 1
                    if name == "endloop":
                        self.aL = self.aL + f[5]
                    self.active = f[2] & ~f[7] & (f[3] < f[4])
                    if self.active.any():
                        nxt = f[1] + 1
                    else:
                        stack.pop()
                        self.active = f[2]
                        self.aL = f[6]
                elif name in ("break", "breakc", "breakp"):
                    if name == "break":
                        hit = self.active
                    elif name == "breakc":
                        hit = self.active & COMPARE[ins.ctrl & 7](self.scalar(ins, 0), self.scalar(ins, 1))
                    else:
                        tok = ins.srcs[0][0]
                        v = self.p[:, SWZ[(tok >> 16) & 0xFF][0]]
                        hit = self.active & (~v if (tok >> 24) & 0xF == 13 else v)
                    for f in reversed(stack):
                        if f[0] == "loop":
                            f[7] = f[7] | hit
                            break
                        f[1] = f[1] & ~hit
                    else:
                        self.fail(ins, "break outside a loop")
                    self.active = self.active & ~hit
                elif name == "nop":
                    pass
                elif name == "texkill":
                    tok = ins.dst[0]
                    r = self.fetch(ins, tok, ins.dst[1])
                    wm = (tok >> 16) & 0xF
                    comps = [k for k in range(4) if (wm >> k) & 1]
                    self.killed |= self.active & (r[:, comps] < 0).any(1)
                else:
                    self.alu(ins)
                pc = nxt
        return self.out, self.written, self.killed

    def alu(self, ins):
        name = ins.name
        s = lambda k: self.src(ins, k)  # noqa: E731
        if name == "mov":
            v = s(0)
        elif name == "add":
            v = s(0) + s(1)
        elif name == "sub":
            v = s(0) - s(1)
        elif name == "mul":
            v = s(0) * s(1)
        elif name == "mad":
            v = s(0) * s(1) + s(2)
        elif name == "dp3":
            v = (s(0)[:, :3] * s(1)[:, :3]).sum(1)
        elif name == "dp4":
            v = (s(0) * s(1)).sum(1)
        elif name == "dp2add":
            v = (s(0)[:, :2] * s(1)[:, :2]).sum(1) + self.scalar(ins, 2)
        elif name == "rcp":
            v = 1.0 / self.scalar(ins, 0)          # 1/0 = +-inf
        elif name == "rsq":
            v = 1.0 / np.sqrt(np.abs(self.scalar(ins, 0)))
        elif name == "exp":
            v = np.exp2(self.scalar(ins, 0))
        elif name == "log":
            v = np.log2(np.abs(self.scalar(ins, 0)))
        elif name == "pow":
            v = np.exp2(self.scalar(ins, 1) * np.log2(np.abs(self.scalar(ins, 0))))
        elif name in ("dsx", "dsy"):
            # Screen-space derivatives: a fixed affine function of the operand
            # (each shader takes them of the same values, so any mock works),
            # or 0 with --derivs zero.
            if DERIVS_ZERO:
                v = np.zeros_like(s(0))
            else:
                v = (0.37 * s(0) + 0.1) if name == "dsx" else (-0.23 * s(0) + 0.05)
        elif name == "frc":
            a = s(0)
            v = a - np.floor(a)
        elif name == "nrm":
            a = s(0)
            v = a * (1.0 / np.sqrt((a[:, :3] * a[:, :3]).sum(1)))[:, None]
        elif name == "max":
            a, b = s(0), s(1)
            v = np.maximum(a, b) if self.strict_nan else np.where(a >= b, a, b)
        elif name == "min":
            a, b = s(0), s(1)
            v = np.minimum(a, b) if self.strict_nan else np.where(a < b, a, b)
        elif name == "cmp":
            v = np.where(s(0) >= 0, s(1), s(2))
        elif name == "lrp":
            a, b, c = s(0), s(1), s(2)
            v = a * (b - c) + c
        elif name == "slt":
            v = (s(0) < s(1)).astype(np.float64)
        elif name == "sge":
            v = (s(0) >= s(1)).astype(np.float64)
        elif name == "sgn":
            v = np.sign(s(0))
        elif name == "abs":
            v = np.abs(s(0))
        elif name == "crs":
            a, b = s(0), s(1)
            v = np.zeros_like(a)
            v[:, :3] = np.cross(a[:, :3], b[:, :3])
        elif name == "sincos":
            a = self.scalar(ins, 0)
            v = np.stack([np.cos(a), np.sin(a), np.zeros_like(a), np.zeros_like(a)], 1)
        elif name == "setp":
            v = COMPARE[ins.ctrl & 7](s(0), s(1))
        elif name in ("texld", "texldl", "texldd"):
            coord = s(0)
            if name == "texld" and ins.ctrl & 3 == 1:  # texldp
                coord = coord / coord[:, 3:4]
            # texldb (ctrl 2) / texldl / texldd: the mocks have no mips.
            v = self.sample(ins, coord, ins.srcs[1][0])
        else:
            self.fail(ins, "unsupported opcode")
        self.write(ins, v)


# ---- comparison ----------------------------------------------------------
def out_name(key, comp):
    rt, r = key
    if rt == R_OUTPUT:
        return "o(usage %d.%d).%s" % (r[0], r[1], "xyzw"[comp])
    return ("oDepth" if rt == R_DEPTHOUT else "oC%d.%s" % (r, "xyzw"[comp]))


def compare(a, b, trials, tol):
    """-> (ok, max error, message)."""
    oa, wa, ka = a
    ob, wb, kb = b
    msgs = []
    if wa != wb:
        msgs.append("written outputs differ: ours %s, orig %s" % (
            {out_name(k, 0)[:3]: "%x" % m for k, m in wb.items()},
            {out_name(k, 0)[:3]: "%x" % m for k, m in wa.items()}))
    bad = ka != kb
    worst, first = 0.0, None
    if bad.any():
        lane = int(np.argmax(bad))
        first = (lane, "texkill differs (orig killed %s, ours %s)" % (bool(ka[lane]), bool(kb[lane])))
    alive = ~(ka | kb)
    for key in sorted(set(wa) & set(wb)):
        m = wa[key] & wb[key]
        for comp in range(4):
            if not (m >> comp) & 1:
                continue
            x, y = oa[key][:, comp], ob[key][:, comp]
            both_nan = np.isnan(x) & np.isnan(y)
            same = (x == y) | both_nan
            err = np.abs(x - y)
            scale = np.maximum(1.0, np.maximum(np.abs(x), np.abs(y)))
            rel = np.where(same, 0.0, np.where(np.isnan(err), np.inf, err / scale))
            rel = np.where(alive, rel, 0.0)
            worst = max(worst, float(rel.max()))
            fail = rel > tol
            if fail.any():
                lane = int(np.argmax(fail))
                if first is None or lane < first[0]:
                    first = (lane, "%s: orig %.6g, ours %.6g" % (out_name(key, comp), x[lane], y[lane]))
    ok = first is None and not msgs
    if first is not None:
        lane, what = first
        msgs.append("first failing trial %d: %s; %s" % (lane, what, trials.summary(lane)))
    return ok, worst, msgs


# ---- the bloom chain's packing, dropped (reimpl/shaders/bloom.hlsli) -------
# The originals pack the bloom chain's HDR values into 16-bit integer targets
# and unpack them on reading; ours keep them linear in fp16 targets, which is
# unpack(pack(y)) = clamp(y, 0, 11871.73). So for these entries the original reads
# the packed samplers through its own packing and its packed output is
# unpacked, while ours reads and writes the values themselves (marked
# "[bloom linear]"). The mocks are HDR there: m^2 times a per-trial scale of
# 1, 30, 3000 or 20000 (the last beyond the range, so the clamp is checked).
# Registry symbol -> (packed samplers, packed output).
BLOOM_CHAIN = {
    "PgDownSampleFP2": ((), True),
    "PgDownSampleFP3": (("diffuseMap",), True),
    "PgBlurHFP": (("diffuseMap",), True),
    "PgBlurVFP": (("diffuseMap",), True),
    "PgBloomCombinerFP": (("blurMap", "blurMap2", "blurMap3", "blurMap4"), True),
    "PgToneMappingFP": (("blurMap", "blurMap2"), False),
}
BLOOM_SCALES = (1.0, 30.0, 3000.0, 20000.0)


def _f(v):
    return float(np.float32(v))  # the originals' def constants are float32


def bloom_pack(y):
    """The originals' packing (PgDownSampleFP2's tail), with their float32
    constants (1/1.85 and 1/255, to the last bit)."""
    with np.errstate(all="ignore"):
        return (np.clip(y, 0, 1) * _f(0.375) +
                np.clip(y - 1, 0, _f(11957)) ** _f(1 / 1.85) * _f(1 / 255))


def bloom_unpack(x):
    """The originals' unpacking (every bloom reader's), with their float32
    constants (8/3, to the last bit)."""
    return np.clip(x, 0, _f(0.375)) * _f(8 / 3) + (np.clip(x - _f(0.375), 0, _f(0.625)) * _f(255)) ** _f(1.85)


# ---- the originals' normal-map z, corrected (normal_map.hlsli) ------------
NORMAL_SAMPLER = "normalMap"

# PgBillboardTreeFP's gNormalmap: the original reads it as xyz, ours as the
# two-channel encoding (x in alpha, y in green, z reconstructed) with x times
# BILLBOARD_NORMAL_X_SIGN (reimpl/shaders/PgBillboardTreeFP.hlsl
# kBillboardNormalXSign), a deliberate fix in both shadings. Its trial texels
# are made valid under both decodes (billboard_normal_texel), so the two
# shaders see the same normal and everything else is compared.
BILLBOARD_NORMAL_SAMPLER = "gNormalmap"
BILLBOARD_NORMAL_X_SIGN = 1.0


def billboard_normal_texel(out):
    """A texel both decodes read as the same normal: x (alpha) and y (green)
    within the unit disc, red = x times the sign, blue = the reconstructed z."""
    xy = out[:, [3, 1]] * 2 - 1
    r = np.linalg.norm(xy, axis=1, keepdims=True)
    xy = np.where(r > 1, xy / np.maximum(r, 1e-12), xy)
    z = np.sqrt(np.clip(1 - (xy * xy).sum(axis=1), 0, None))
    x, y = xy[:, 0], xy[:, 1]
    return np.stack([(BILLBOARD_NORMAL_X_SIGN * x + 1) / 2, (y + 1) / 2, (z + 1) / 2, (x + 1) / 2], 1)
OP_MUL, OP_MAD = 5, 4


def src_reg(tok):
    return reg_type(tok), tok & 0x7FF


def fix_normal_z(words):
    """Every original reading normalMap rebuilds z as sqrt(|1 - x^2 - 2y|):
    the compiled `mad t.c, h, k, r` with h = y/2 (replicated) and k a def
    constant of -4, r = 1 - x^2. Ours reconstruct it correctly, a deliberate
    difference in both shadings, so the original is corrected in memory
    before comparing:
        mul     f.x, h, h          (f: a temp the shader doesn't use)
        mad_sat t.c, f.x, k, r     (= saturate(1 - x^2 - y^2))
    Everything else is still compared. Returns (words, corrected?)."""
    prog, defs, _, ctab = decode(words)
    if NORMAL_SAMPLER not in ctab:
        return words, False
    consts = {d[1] & 0x7FF: [f32(v) for v in d[2]] for d in defs if d[0] == "def"}
    hits = []
    for ins in prog:
        if ins.op != OP_MAD or ins.pred or len(ins.srcs) != 3:
            continue
        (dtok, drel), (s0, r0), (s1, r1), (s2, r2) = ins.dst, *ins.srcs
        if src_reg(s1)[0] != R_CONST or src_reg(s1)[1] not in consts or (s1 >> 24) & 0xF:
            continue
        sw = (s1 >> 16) & 0xFF
        comps = {(sw >> (2 * k)) & 3 for k in range(4)}
        if len(comps) != 1 or consts[src_reg(s1)[1]][comps.pop()] != -4.0:
            continue
        hits.append(ins)
    if len(hits) != 1:
        raise EmuError("normal-map z: expected one mad by -4, found %d" % len(hits))
    ins = hits[0]
    (dtok, drel), (s0, r0), (s1, r1), (s2, r2) = ins.dst, *ins.srcs
    mask = (dtok >> 16) & 0xF
    if drel or r0 or r2 or reg_type(dtok) != R_TEMP or mask not in (1, 2, 4, 8) or (dtok >> 20) & 0xF:
        raise EmuError("normal-map z: unexpected operands in the mad")
    used = {tok & 0x7FF for x in prog for tok, _ in ([x.dst] if x.dst else []) + list(x.srcs)
            if reg_type(tok) == R_TEMP}
    free = max(used, default=-1) + 1
    if free >= 32:
        raise EmuError("normal-map z: no free temp")
    temp = dtok & ~0x7FF & ~(0xF << 16) & ~(0xF << 20)  # dtok's register type bits, no mask/modifier
    f_dst = temp | free | (1 << 16)                     # f.x
    f_src = temp | free | (1 << 31)                     # f.xxxx (swizzle 0, no modifier)
    # Locate the mad's tokens: instructions are emitted in order.
    i, k = 1, -1
    while i < len(words):
        t = words[i]
        op = t & 0xFFFF
        if op == 0xFFFE:
            i += 1 + ((t >> 16) & 0x7FFF)
            continue
        n = (t >> 24) & 0xF
        if OPS.get(op) not in ("dcl", "def", "defi", "defb"):
            k += 1
            if k == ins.index:
                break
        i += 1 + n
    if words[i] != ins.raw:
        raise EmuError("normal-map z: lost the mad in the token stream")
    mul = [(words[i] & ~0xFFFF & ~(0xF << 24)) | OP_MUL | (3 << 24), f_dst, s0, s0]
    mad = [words[i], dtok | (1 << 20), f_src, s1, s2]
    return list(words[:i]) + mul + mad + list(words[i + 5:]), True


MATERIAL_DIFFUSE = 93  # materialData[0], c93
DST_SAT = 1 << 20      # the _sat result modifier


def clamps_direct_light(sym):
    """The families whose originals clamp the direct light to 1 and whose
    classic ports no longer do (docs/reverse_engineering/direct_light_clamp.md)."""
    return sym.startswith("PgFastFP") or (sym.startswith("PgDiff") and not sym.startswith("PgDiffRefract"))


def reaching_writes(prog, upto, reg):
    """For each component of temp `reg`, the indices of the instructions whose
    write of it can reach instruction `upto` (forward over the structured flow:
    if/else/endif merge both arms, a loop body may run or not; predicated
    writes don't kill). -1 stands for the value at entry."""
    state = [frozenset([-1])] * 4
    stack = []
    for ins in prog[:upto]:
        if ins.name in ("if", "ifc"):
            stack.append(["if", list(state), None])
        elif ins.name == "else":
            stack[-1][2] = list(state)
            state = list(stack[-1][1])
        elif ins.name == "endif":
            _, entry, then = stack.pop()
            other = then if then is not None else entry
            state = [a | b for a, b in zip(state, other)]
        elif ins.name in ("rep", "loop"):
            stack.append(["loop", list(state), None])
        elif ins.name in ("endrep", "endloop"):
            _, entry, _ = stack.pop()
            state = [a | b for a, b in zip(state, entry)]
        elif ins.dst is not None:
            dtok = ins.dst[0]
            if reg_type(dtok) == R_TEMP and dtok & 0x7FF == reg:
                for c in range(4):
                    if (dtok >> 16) & (1 << c):
                        state[c] = state[c] | {ins.index} if ins.pred else frozenset([ins.index])
    return state


def fix_direct_clamp(words):
    """The PgDiff and PgFastFP originals saturate the direct light (sun, rim,
    SSS and local diffuse) before it multiplies materialData[0]; ours don't, a
    deliberate difference in classic. The original is corrected in memory: the
    _sat is dropped from the writes of the temp components that the single
    materialData[0] mul/mad reads and that reach it (one per branch arm, e.g.
    `mov_sat r1.xyz, r1` in both arms of a light-count if/else; `mad_sat
    r0.yzw, ...` where the compiler swizzled). Every reaching write must
    saturate, else the clamp is elsewhere and this raises. Returns (words,
    writes stripped)."""
    prog = decode(words)[0]
    users = [ins for ins in prog if ins.op in (OP_MUL, OP_MAD) and not ins.pred and
             any(src_reg(t) == (R_CONST, MATERIAL_DIFFUSE) for t, _ in ins.srcs[:2])]
    if len(users) != 1:
        raise EmuError("direct clamp: expected one materialData[0] mul/mad, found %d" % len(users))
    user = users[0]
    temps = [t for t, _ in user.srcs[:2] if src_reg(t)[0] == R_TEMP]
    if len(temps) != 1:
        raise EmuError("direct clamp: the materialData[0] product has no single temp factor")
    reg = temps[0] & 0x7FF
    # The temp's components the product reads: its swizzle at each written component.
    wmask, sw = (user.dst[0] >> 16) & 0xF, (temps[0] >> 16) & 0xFF
    state = reaching_writes(prog, user.index, reg)
    writers = set()
    for c in range(4):
        if wmask & (1 << c):
            writers |= state[(sw >> (2 * c)) & 3]
    if -1 in writers:
        raise EmuError("direct clamp: r%d read before it is written" % reg)
    out = list(words)
    for w in sorted(writers):
        dtok = prog[w].dst[0]
        if not dtok & DST_SAT:
            raise EmuError("direct clamp: a reaching write of r%d doesn't saturate" % reg)
        k = prog[w].pos + 1  # the dst token follows the instruction token
        if out[k] != dtok:
            raise EmuError("direct clamp: lost the dst token")
        out[k] = dtok & ~DST_SAT
    return out, len(writers)


OUTPUT_MAX_PC = {0x46EA6000: 0x42000000, 0xC6EA6000: 0xC2000000}  # +-30000.0f -> +-32.0f


def fix_output_clamp(words):
    """The originals clamp their final colour at 30000, ours at 32 as the Xbox
    360 shaders do (reimpl/shaders/output.hlsli), a deliberate difference in
    both shadings. The original is corrected in memory: every def component of
    +-30000 becomes +-32 (the clamp's only use of the value, e.g. the water's
    `colour - 30000 >= 0` test; a second use would show as a difference). Returns (words, components changed)."""
    out = list(words)
    changed = 0
    i = 1
    while i < len(out):
        t = out[i]
        op = t & 0xFFFF
        if t == 0x0000FFFF:
            break
        if op == 0xFFFE:
            i += 1 + ((t >> 16) & 0x7FFF)
            continue
        n = (t >> 24) & 0xF
        if OPS.get(op) == "def":
            for k in range(i + 2, i + 1 + n):
                if out[k] in OUTPUT_MAX_PC:
                    out[k] = OUTPUT_MAX_PC[out[k]]
                    changed += 1
        i += 1 + n
    return out, changed


# Entries whose original saturates its colour output and ours doesn't: the
# eye adaptation, unclamped as on the Xbox 360 (docs/bloom.md).
UNSATURATED_OUTPUT = {"PgAdaptiveLuminanceFP"}


def fix_output_saturate(words):
    """Drops the _sat of every write to a colour output. Returns (words, writes)."""
    out = list(words)
    n = 0
    for ins in decode(words)[0]:
        if ins.dst is not None and reg_type(ins.dst[0]) == R_COLOROUT and ins.dst[0] & DST_SAT:
            out[ins.pos + 1] = ins.dst[0] & ~DST_SAT
            n += 1
    if n == 0:
        raise EmuError("output saturate: no saturating colour write")
    return out, n


# The stock depth comparers, reversed-Z (docs/depth_precision.md): the
# originals are reversed in memory so everything else is still compared.
#   Pg2DDepthFP: the farthest of its taps is the min (every max -> min);
#   PgZPassWaterFP: keeps own >= stored (the texkill's cmp tests -(stored - own)).
REVERSED_Z = {"Pg2DDepthFP", "PgZPassWaterFP"}

# The projected vertex shaders (kProjectedVs), reversed-Z: ours get a camera
# matrix with the depth row mirrored, z' = w - z, and read the stock-sense
# depth as w - z'. The original runs with the stock row (its constant register
# r becomes c[w] - c[r]); ours must match it, with the position's z = w - z.
# Outputs that carry the projected depth z/w on (usage, index, component)
# stay reversed in ours, 1 - the original's (the readers linearise them with
# the view's reversed terms).
# sym: (depth row register, w row register, z/w outputs).
REVERSED_Z_VS = {
    "PgCloudRenderVP2": (2, 3, ()),
    # COLOR0.w: the surface's z/w, which PgWaterFP* linearises.
    "PgWaterVP0_NVT": (31, 32, ((USAGE_COLOR, 0, 3),)),
    "PgWaterVP3_NVT": (37, 38, ((USAGE_COLOR, 0, 3),)),
    "PgWaterVP5_NVT": (49, 50, ((USAGE_COLOR, 0, 3),)),
}
OP_MIN = next(op for op, name in OPS.items() if name == "min")


def fix_reversed_z(words, sym):
    """The original in the reversed-Z sense. Returns (words, changes)."""
    out = list(words)
    n = 0
    for ins in decode(words)[0]:
        if sym == "Pg2DDepthFP" and ins.name == "max":
            out[ins.pos] = (ins.raw & ~0xFFFF) | OP_MIN
            n += 1
        elif sym == "PgZPassWaterFP" and ins.name == "cmp":
            if ins.srcs[0][1] is not None or ins.pred:
                raise EmuError("reversed-Z: unexpected cmp operand form")
            out[ins.pos + 2] = negate_src(ins.srcs[0][0])
            n += 1
    if n == 0:
        raise EmuError("reversed-Z: nothing to reverse in " + sym)
    return out, n


# ---- perturbation (demonstrates that differences are caught) -------------
def negate_src(tok):
    """Toggle a source operand's negation: none <-> neg, abs <-> absneg."""
    mod = (tok >> 24) & 0xF
    flip = {0: 1, 1: 0, 11: 12, 12: 11}
    if mod not in flip:
        raise EmuError("cannot negate a source with modifier %d" % mod)
    return (tok & ~(0xF << 24)) | (flip[mod] << 24)


def perturb(words, how):
    w = list(words)
    i = 1
    last_oc0 = None
    ndef, want = 0, int(how.split(":")[1]) if how.startswith("def:") else 0
    while i < len(w):
        t = w[i]
        op = t & 0xFFFF
        if t == 0x0000FFFF:
            break
        if op == 0xFFFE:
            i += 1 + ((t >> 16) & 0x7FFF)
            continue
        n = (t >> 24) & 0xF
        name = OPS.get(op)
        if how.startswith("def") and name == "def":
            if ndef < want:
                ndef += 1
                i += 1 + n
                continue
            for k in range(4):
                w[i + 2 + k] = struct.unpack("<I", struct.pack("<f", f32(w[i + 2 + k]) + 0.01))[0]
            return w, "def c%d += 0.01" % (w[i + 1] & 0x7FF)
        if name not in NO_DST and name not in ("dcl", "def", "defi", "defb", "texkill") and n >= 2:
            d = w[i + 1]
            if reg_type(d) == R_COLOROUT and (d & 0x7FF) == 0:
                last_oc0 = i
        i += 1 + n
    if how == "neg" and last_oc0 is not None:
        w[last_oc0 + 2] = negate_src(w[last_oc0 + 2])
        return w, "negated src0 of %s at token %d" % (OPS[w[last_oc0] & 0xFFFF], last_oc0)
    raise EmuError("nothing to perturb (%s)" % how)


LUMA = np.array([0.299, 0.587, 0.114])
LIGHT_SUFFIXES = ("_pl_sl_li", "_pl_sl", "_pl_li", "_sl_li", "_pl", "_sl")
# --modern-finite's luminance run: the TEXCOORD indices of the atmosphere's
# extinction and inscatter, by symbol prefix (else 4, 5: PgDiff*, terrain,
# PgFastFP).
ATMOSPHERE = (("PgScrubLightFP", (5, 6)), ("PgBillboardTreeFP", (3, 4)), ("PgDecal2FP", (5, 7)))
USAGE_TEXCOORD = 5


def atmosphere_texcoords(sym):
    for prefix, idx in ATMOSPHERE:
        if sym.startswith(prefix):
            return idx
    return (4, 5)


def all_finite(result):
    out, written, killed = result
    ok = np.ones(len(killed), bool)
    for key, mask in written.items():
        for comp in range(4):
            if (mask >> comp) & 1:
                ok &= np.isfinite(out[key][:, comp])
    return ok | killed


def modern_finite(container, registry, gen, opts):
    """--modern-finite: see the docstring."""
    # (hash, offset, modern symbol, re-encode?): a modern build's output is
    # linear light, re-encoded (^1/2.2) for the luminance ratio against the
    # original, but the post chain's (kPostChain), compared as it is.
    entries = [(h, off, sym, not post) for h, off, sym, _cam, post in modern_entries(registry)]
    if opts["--only"]:
        entries = [e for e in entries if opts["--only"] in (e[0], e[2], e[2][:-len("_modern")])]
    if not entries:
        print("no registry entries with a modern symbol found in", registry)
        return 2
    ntrials = int(opts["--trials"])
    bad = errors = degenerate = 0
    families = {}
    t0 = time.time()
    for idx, (h, off, sym, encode) in enumerate(entries):
        try:
            orig, _ = fix_normal_z(words_at(container, int(off, 16)))
            if clamps_direct_light(sym):
                orig, _ = fix_direct_clamp(orig)
            orig, _ = fix_output_clamp(orig)
            path = os.path.join(gen, sym + ".h")
            if not os.path.exists(path):
                raise EmuError("no generated header %s (build first)" % path)
            ours = load_generated(path)
            trials = Trials(ntrials, np.random.default_rng([int(opts["--seed"]), idx]), decode(orig)[3])
            if opts["--shadow"] == "lit":
                trials.shadow = np.where(trials.shadow > 0, 1e9, -1e9)
            ro = Machine(orig, trials, "orig " + sym, strict_nan=True).run()
            rn = Machine(ours, trials, "modern " + sym, strict_nan=True).run()
            fo, fn = all_finite(ro), all_finite(rn)
            # The luminance run: same trials, the atmosphere neutral.
            lum = Trials(ntrials, np.random.default_rng([int(opts["--seed"]), idx]), decode(orig)[3])
            if opts["--shadow"] == "lit":
                lum.shadow = np.where(lum.shadow > 0, 1e9, -1e9)
            ext, insc = atmosphere_texcoords(sym)
            lum.inputs[(USAGE_TEXCOORD, ext)] = np.ones((ntrials, 4))
            lum.inputs[(USAGE_TEXCOORD, insc)] = np.zeros((ntrials, 4))
            lo_run = Machine(orig, lum, "orig " + sym).run()
            ln_run = Machine(ours, lum, "modern " + sym).run()
        except EmuError as e:
            print("ERR %s %-44s %s" % (h, sym, e))
            errors += 1
            continue
        lost = fo & ~fn
        key = (R_COLOROUT, 0)
        co, cn = lo_run[0][key][:, :3], ln_run[0][key][:, :3]
        if encode:
            with np.errstate(all="ignore"):
                cn = np.abs(cn) ** (1 / 2.2)
        lo, ln = co @ LUMA, cn @ LUMA
        both = all_finite(lo_run) & all_finite(ln_run) & ~(lo_run[2] | ln_run[2]) & \
            (co.max(1) < 30000) & (cn.max(1) < 30000)
        ratio = ln[both].mean() / lo[both].mean() if both.any() else float("nan")
        family = sym[:-len("_modern")]
        for suf in LIGHT_SUFFIXES:
            if family.endswith(suf):
                family = family[:-len(suf)]
                break
        f = families.setdefault(family, [0.0, 0.0])
        f[0] += ln[both].sum()
        f[1] += lo[both].sum()
        # The degenerate trials: random (not PLAUSIBLE) light constants, whose
        # spot ranges/cones come out as 0^-e = inf radiance (Trials.spot_lights).
        lost_plausible = lost & trials.plausible
        degenerate += int((lost & ~trials.plausible).sum())
        print("%s %s %-44s modern-only non-finite %d/%d (plausible lights %d)  orig finite %d  lum ratio %.3f" % (
            "ok " if not lost_plausible.any() else "BAD", h, sym, int(lost.sum()), ntrials,
            int(lost_plausible.sum()), int(fo.sum()), ratio))
        if lost.any():
            lane = int(np.argmax(lost_plausible if lost_plausible.any() else lost))
            print("    first: trial %d: %s" % (lane, trials.summary(lane)))
        bad += bool(lost_plausible.any())
    print("luminance ratio (modern / classic) per family:")
    for family, (n, o) in sorted(families.items()):
        print("    %-34s %.3f" % (family, n / o if o else float("nan")))
    print("%d of %d modern entries with modern-only non-finite trials on plausible lights, %d errors; "
          "%d more on random light constants (%d trials each, %.1f s)" % (
              bad, len(entries), errors, degenerate, ntrials, time.time() - t0))
    return 2 if errors else (1 if bad else 0)


def main():
    argv = sys.argv[1:]
    opts = {"--trials": "1000", "--seed": "1", "--tol": "1e-4", "--only": None, "--perturb": None, "--shadow": None,
            "--derivs": None}
    self_test = False
    finite = False
    pos = []
    k = 0
    while k < len(argv):
        a = argv[k]
        if a in opts:
            if k + 1 >= len(argv):
                print(__doc__)
                return 2
            opts[a] = argv[k + 1]
            k += 2
            continue
        if a == "--self":
            self_test = True
        elif a == "--modern-finite":
            finite = True
        elif a.startswith("-"):
            print(__doc__)
            return 2
        else:
            pos.append(a)
        k += 1
    if not pos or opts["--derivs"] not in (None, "zero"):
        print(__doc__)
        return 2
    global DERIVS_ZERO
    DERIVS_ZERO = opts["--derivs"] == "zero"
    container = open(pos[0], "rb").read()
    registry = pos[1] if len(pos) > 1 else os.path.join(ROOT, "src/carrier/hooks/shader_reimpl.cpp")
    gen = pos[2] if len(pos) > 2 else os.path.join(ROOT, "build/win32/generated/shaders")
    if finite:
        return modern_finite(container, registry, gen, opts)
    entries = classic_entries(registry)
    projected = projected_vs(registry)
    if opts["--only"]:
        entries = [e for e in entries if opts["--only"] in (e[0], e[2])]
    if not entries:
        print("no registry entries found in", registry)
        return 2
    ntrials, tol = int(opts["--trials"]), float(opts["--tol"])
    bad = errors = 0
    t0 = time.time()
    for idx, (h, off, sym) in enumerate(entries):
        note = ""
        try:
            orig, fixed = fix_normal_z(words_at(container, int(off, 16)))
            if fixed:
                note += "  [normal z fixed]"
            if clamps_direct_light(sym):
                orig, stripped = fix_direct_clamp(orig)
                note += "  [direct unclamped: %d]" % stripped
            orig, outs = fix_output_clamp(orig)
            if outs:
                note += "  [out 32]"
            if sym in UNSATURATED_OUTPUT:
                orig, _ = fix_output_saturate(orig)
                note += "  [output unsaturated]"
            if sym in REVERSED_Z:
                orig, _ = fix_reversed_z(orig, sym)
                note += "  [reversed-Z]"
            if self_test:
                ours = list(orig)
            else:
                path = os.path.join(gen, sym + ".h")
                if not os.path.exists(path):
                    raise EmuError("no generated header %s (build first)" % path)
                ours = load_generated(path)
            if opts["--perturb"]:
                ours, note = perturb(ours, opts["--perturb"])
                note = "  [perturbed: %s]" % note
            # Same seed per entry for both shaders; distinct per entry.
            trials = Trials(ntrials, np.random.default_rng([int(opts["--seed"]), idx]), decode(orig)[3])
            if opts["--shadow"] == "lit":
                # Fully lit or fully shadowed only: every cascade agrees, so a
                # deliberate change in which cascades are looked up and how
                # they're mixed (the cascade blend band) can't change the
                # result, and everything else is still compared.
                trials.shadow = np.where(trials.shadow > 0, 1e9, -1e9)
                note += "  [shadow lit/dark]"
            else:
                trials.shadow_texels = shadow_taps(orig) >= 9
                if trials.shadow_texels:
                    note += "  [9-tap: texel shadow]"
            mo, mn = Machine(orig, trials, "orig " + sym), Machine(ours, trials, "ours " + sym)
            mirrored = REVERSED_Z_VS.get(sym) if not self_test else None
            if mirrored:
                zr, wr, _ = mirrored
                mo.c[:, zr] = mo.c[:, wr] - mo.c[:, zr]
                note += "  [reversed-Z: c%d mirrored]" % zr
            bloom = BLOOM_CHAIN.get(sym) if not self_test else None
            if bloom:
                mo.bloom_packed = mn.bloom_packed = frozenset(bloom[0])
                mo.bloom_pack = True
                note += "  [bloom linear]"
            ro = mo.run()
            rn = mn.run()
            if mirrored:
                pos = (R_OUTPUT, (USAGE_POSITION, 0))
                ro[0][pos][:, 2] = ro[0][pos][:, 3] - ro[0][pos][:, 2]
                for usage, index, comp in mirrored[2]:
                    ro[0][(R_OUTPUT, (usage, index))][:, comp] = 1 - ro[0][(R_OUTPUT, (usage, index))][:, comp]
            if bloom and bloom[1]:
                for key in ro[0]:
                    if key[0] == R_COLOROUT:
                        ro[0][key] = bloom_unpack(ro[0][key])
        except EmuError as e:
            print("ERR %s %-26s %s" % (h, sym, e))
            errors += 1
            continue
        with np.errstate(all="ignore"):
            ok, worst, msgs = compare(ro, rn, trials, tol)
        if orig[0] == VS_VERSION and not self_test and ok and sym not in projected:
            # The screen-space vertex shaders: compared above with the depth
            # flag off (c255 = 0); with it on, the position's z must be w - z.
            note += "  [depth flag off; on: z = w - z]"
            try:
                trials.c[:, VS_DEPTH_FLAG] = 1.0
                ron = Machine(ours, trials, "ours " + sym + " (flag on)").run()
                trials.c[:, VS_DEPTH_FLAG] = 0.0
            except EmuError as e:
                print("ERR %s %-26s %s" % (h, sym, e))
                errors += 1
                continue
            pos = (R_OUTPUT, (USAGE_POSITION, 0))
            expect = ({k: v.copy() for k, v in ro[0].items()}, ro[1], ro[2])
            if pos in expect[0]:
                expect[0][pos][:, 2] = expect[0][pos][:, 3] - expect[0][pos][:, 2]
            with np.errstate(all="ignore"):
                ok, worst_on, msgs = compare(expect, ron, trials, tol)
            worst = max(worst, worst_on)
        print("%s %s %-26s max err %.2e%s" % ("ok " if ok else "BAD", h, sym, worst, note))
        for m in msgs:
            print("    " + m)
        bad += not ok
    print("%d of %d differ, %d errors (%d trials, tol %g, %.1f s)" % (
        bad, len(entries), errors, ntrials, tol, time.time() - t0))
    return 2 if errors else (1 if bad else 0)


if __name__ == "__main__":
    sys.exit(main())
