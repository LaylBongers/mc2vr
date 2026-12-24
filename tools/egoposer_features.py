"""The poser server's feature builder and forward kinematics, in Python.

The reference for src/poser/features.cpp and src/poser/body.cpp: both follow
docs/egoposer.md and docs/poser_server.md ("Feature builder"), and
tools/test/test_poser.cpp compares them through build/data/egoposer/reference.bin
(written by tools/egoposer_export.py). Keep the two in step: every constant
below has a twin in src/poser/features.hpp.

Input: the carrier's 60 Hz tracking samples (OpenXR STAGE: +X right, +Y up,
-Z forward, metres; quaternions xyzw). Output: the network's 80 x 60 input
window and, from the network's output, the 22 joints back in STAGE space.
All math in float64; the window is handed over as float32.
"""
import math

import numpy as np

T = 80           # window frames (60 Hz)
SAMPLE_GAP = 1   # poser_shm::kSampleGap
POSE_VALID = 0x3 # orientation + position valid
SLOTS = (0, 1, 2)  # head (VIEW), grip L, grip R in poser_shm::Sample.pose

# Body flags (poser_shm::kBody*).
HEAD_HELD, LEFT_HELD, RIGHT_HELD, LEFT_REST, RIGHT_REST, WINDOW_PADDED = 1, 2, 4, 8, 16, 32

# STAGE -> AMASS world (Z up): p_A = W p_X (docs/egoposer.md).
W = np.array([[1, 0, 0], [0, 0, -1], [0, 1, 0]], float)
# View axes -> SMPL head axes (x left, y up, z forward).
HEAD_AXES = np.diag([-1.0, 1.0, -1.0])
# The grip -> wrist mapping (rotation C, offset O per hand) is derived from the
# SMPL-H template by tools/egoposer_export.py (bake_grip) and baked into
# rest_joints.bin: Rest.grip_rot / Rest.grip_off (docs/egoposer.md).
# A hand never seen valid yet: this far from the head (STAGE metres, in the
# head's yaw frame: x right, y up, -z forward), grip axes = the head's yaw.
REST_HAND = [np.array([-0.2, -0.6, -0.1]), np.array([0.2, -0.6, -0.1])]
# Hand relaxation (poser_shm.hpp kHandRelaxS / kHandReturnS) on the 60 Hz grid.
SAMPLE_DT = 1.0 / 60.0
HAND_RELAX_S, HAND_RETURN_S = 0.3, 0.2


def blend_rot(a, b, t):
    """The lerped matrix, orthonormalized (Gram-Schmidt): features.cpp blend_rot."""
    m = a * (1 - t) + b * t
    c0 = m[:, 0] / np.linalg.norm(m[:, 0])
    c1 = m[:, 1] - c0 * (m[:, 1] @ c0)
    c1 = c1 / np.linalg.norm(c1)
    return np.stack([c0, c1, np.cross(c0, c1)], axis=1)
# A head never seen valid yet (never happens with a live HMD).
REST_HEAD_HEIGHT = 1.6


def quat_to_mat(q):
    x, y, z, w = (float(v) for v in q)
    n = math.sqrt(x * x + y * y + z * z + w * w)
    if n < 1e-12:
        return np.eye(3)
    x, y, z, w = x / n, y / n, z / n, w / n
    return np.array([
        [1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
        [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
        [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)],
    ])


def mat_to_quat(R):
    t = R[0, 0] + R[1, 1] + R[2, 2]
    if t > 0:
        s = math.sqrt(t + 1.0) * 2
        q = [(R[2, 1] - R[1, 2]) / s, (R[0, 2] - R[2, 0]) / s, (R[1, 0] - R[0, 1]) / s, 0.25 * s]
    elif R[0, 0] > R[1, 1] and R[0, 0] > R[2, 2]:
        s = math.sqrt(1.0 + R[0, 0] - R[1, 1] - R[2, 2]) * 2
        q = [0.25 * s, (R[0, 1] + R[1, 0]) / s, (R[0, 2] + R[2, 0]) / s, (R[2, 1] - R[1, 2]) / s]
    elif R[1, 1] > R[2, 2]:
        s = math.sqrt(1.0 + R[1, 1] - R[0, 0] - R[2, 2]) * 2
        q = [(R[0, 1] + R[1, 0]) / s, 0.25 * s, (R[1, 2] + R[2, 1]) / s, (R[0, 2] - R[2, 0]) / s]
    else:
        s = math.sqrt(1.0 + R[2, 2] - R[0, 0] - R[1, 1]) * 2
        q = [(R[0, 2] + R[2, 0]) / s, (R[1, 2] + R[2, 1]) / s, 0.25 * s, (R[1, 0] - R[0, 1]) / s]
    return np.array(q)


def rot_x(a):
    c, s = math.cos(a), math.sin(a)
    return np.array([[1, 0, 0], [0, c, -s], [0, s, c]])


def rot_y(a):
    c, s = math.cos(a), math.sin(a)
    return np.array([[c, 0, s], [0, 1, 0], [-s, 0, c]])


def rot_z(a):
    c, s = math.cos(a), math.sin(a)
    return np.array([[c, -s, 0], [s, c, 0], [0, 0, 1]])


def yaw_of(R):
    """The yaw-only rotation of a STAGE view/grip frame (its -Z projected on the floor)."""
    f = R @ np.array([0.0, 0.0, -1.0])
    return rot_y(math.atan2(-f[0], -f[2]))


def sixd(R):
    return np.concatenate([R[:, 0], R[:, 1]])


class Rest:
    """build/data/egoposer/rest_joints.bin, as the server reads it."""

    def __init__(self, parent, joint, eye_mid, sole_y, grip_rot, grip_off):
        self.parent = np.asarray(parent, int)
        self.joint = np.asarray(joint, float)
        self.eye_mid = np.asarray(eye_mid, float)
        self.sole_y = float(sole_y)
        self.eye_height = self.eye_mid[1] - self.sole_y
        self.head_height = self.joint[15, 1] - self.sole_y
        self.o_head = self.joint[15] - self.eye_mid  # eyes -> joint 15, head frame
        # Per hand (left, right): R_wrist = R_grip C, and the wrist joint at
        # p_grip + R_wrist O (O in the wrist frame, template metres).
        self.grip_rot = np.asarray(grip_rot, float).reshape(2, 3, 3)
        self.grip_off = np.asarray(grip_off, float).reshape(2, 3)


def scale_for(rest, player_eye_height):
    return rest.eye_height / player_eye_height if player_eye_height > 0 else 1.0


class Builder:
    """Sample ingestion (hold / rest fallbacks, gaps) and the window."""

    HISTORY = T + 1  # one more than the window: frame 0's predecessor

    def __init__(self):
        self.hist = []  # dicts: gap, head/hands as (pos, R) STAGE, flags, time, grid, hand_tracked
        self.last = [None, None, None]
        self.prev_grid = None
        self.relax = [1.0, 1.0]  # per hand: 0 tracked, 1 relaxed (never tracked yet: relaxed)

    def push(self, s):
        gap = bool(s['flags'] & SAMPLE_GAP) or self.prev_grid is None or s['grid'] != self.prev_grid + 1
        self.prev_grid = s['grid']
        res = [None, None, None]
        flags = 0
        valid = []
        for j, slot in enumerate(SLOTS):
            pos, q, f = s['pose'][slot]
            valid.append((f & POSE_VALID) == POSE_VALID)
            if valid[j]:
                self.last[j] = (np.asarray(pos, float), quat_to_mat(q))
        # The head: held while invalid; never valid yet: a rest height.
        res[0] = self.last[0] if self.last[0] is not None else (np.array([0.0, REST_HEAD_HEIGHT, 0.0]), np.eye(3))
        if not valid[0]:
            flags |= HEAD_HELD
        # The hands relax toward the rest pose beside the hip while invalid, and return.
        ry = yaw_of(res[0][1])
        hand_tracked = [1.0, 1.0]
        for h in range(2):
            j = 1 + h
            if valid[j]:
                self.relax[h] = max(0.0, self.relax[h] - SAMPLE_DT / HAND_RETURN_S)
            else:
                self.relax[h] = min(1.0, self.relax[h] + SAMPLE_DT / HAND_RELAX_S)
            r = self.relax[h]
            rest_pos = res[0][0] + ry @ REST_HAND[h]
            if self.last[j] is not None:
                lp, lr = self.last[j]
                res[j] = (lp * (1 - r) + rest_pos * r, blend_rot(lr, ry, r))
            else:
                res[j] = (rest_pos, ry)
            if not valid[j]:
                flags |= (LEFT_HELD, RIGHT_HELD)[h]
            if r >= 1:
                flags |= (LEFT_REST, RIGHT_REST)[h]
            hand_tracked[h] = 1 - r
        self.hist.append(dict(gap=gap, poses=res, flags=flags, time=s['time'], grid=s['grid'],
                              hand_tracked=hand_tracked))
        if len(self.hist) > self.HISTORY:
            del self.hist[0]

    def window(self, rest, player_eye_height):
        """-> (raw [80,54], feat [80,60], p_head15_A of the newest frame, scale, flags, real frames)."""
        ext = self.hist
        L = len(ext)
        rs = max((i for i, e in enumerate(ext) if e['gap']), default=-1)
        start = max(rs, L - T, 0)
        m = L - start
        pad = T - m
        idx = [start] * pad + list(range(start, L))
        s = scale_for(rest, player_eye_height)

        def conv(e):
            (pe, re), (pl, rl), (pr, rr) = e['poses']
            ra = [W @ re @ HEAD_AXES, W @ rl @ rest.grip_rot[0], W @ rr @ rest.grip_rot[1]]
            pa = [s * (W @ pe) + ra[0] @ rest.o_head,
                  s * (W @ pl) + ra[1] @ rest.grip_off[0],
                  s * (W @ pr) + ra[2] @ rest.grip_off[1]]
            return ra, pa

        cache = {}

        def get(i):
            if i not in cache:
                cache[i] = conv(ext[i])
            return cache[i]

        raw = np.zeros((T, 54))
        for t, e in enumerate(idx):
            ra, pa = get(e)
            has_pred = t >= pad and e > rs and e >= 1
            if has_pred:
                rp, pp = get(e - 1)
            for j in range(3):
                raw[t, 6 * j:6 * j + 6] = sixd(ra[j])
                inc = rp[j].T @ ra[j] if has_pred else np.eye(3)
                raw[t, 18 + 6 * j:24 + 6 * j] = sixd(inc)
                raw[t, 36 + 3 * j:39 + 3 * j] = pa[j]
                raw[t, 45 + 3 * j:48 + 3 * j] = (pa[j] - pp[j]) if has_pred else 0.0
        flags = ext[-1]['flags'] | (WINDOW_PADDED if pad > 0 else 0)
        return raw, preprocess(raw), get(L - 1)[1][0].copy(), s, flags, m


def preprocess(raw):
    """AvatarNet.forward steps 1-2 (spatial, temporal); masking is a no-op with egoposer.pth."""
    x = raw.copy()
    h = x[:, 36:38].copy()
    for o in (36, 39, 42):
        x[:, o:o + 2] -= h
    d = [x[:, o:o + 2] - x[0, o:o + 2] for o in (36, 39, 42)]
    return np.concatenate([x] + d, axis=1)


def decode6d(v):
    a, b = np.asarray(v[0:3], float), np.asarray(v[3:6], float)
    b1 = a / np.linalg.norm(a)
    b2 = b - np.dot(b1, b) * b1
    b2 = b2 / np.linalg.norm(b2)
    return np.column_stack([b1, b2, np.cross(b1, b2)])


def body(root6, pose126, rest, p_head15_a, scale):
    """FK from the network output -> STAGE global rotations, local rotations, positions."""
    L = [decode6d(root6)] + [decode6d(pose126[6 * i:6 * i + 6]) for i in range(21)]
    G = [None] * 22
    P = np.zeros((22, 3))
    G[0] = L[0]
    for i in range(1, 22):
        p = rest.parent[i]
        G[i] = G[p] @ L[i]
        P[i] = P[p] + G[p] @ (rest.joint[i] - rest.joint[p])
    P += p_head15_a - P[15]
    glob = np.stack([W.T @ g for g in G])
    pos = np.stack([W.T @ (p / scale) for p in P])
    return glob, np.stack(L), pos


# ---- temporal filter of the network output (src/poser/filter.cpp) ---------------------------------

# One-euro filter (Casiez, Roussel & Vogel, CHI 2012) on the 22 joints' 6D rotations, per inference
# (docs/poser_server.md "Temporal filter"); parameters derived by tools/egoposer_filter_fit.py.
FILTER_MIN_CUTOFF = 2.58  # Hz
FILTER_BETA = 3.01        # Hz per (1/s) of 6D speed
FILTER_D_CUTOFF = 1.0     # Hz, the speed estimate's own low-pass (Casiez's default)


def one_euro_alpha(cutoff, dt):
    """The exponential smoothing factor of a first-order low-pass at `cutoff` Hz for a step of dt s."""
    return 1.0 / (1.0 + 1.0 / (2.0 * math.pi * cutoff * dt))


class OneEuro6D:
    """Per joint: the 6D vector (root_orient, then the 21 pose_body rows) is filtered as one signal whose
    speed is the norm of its filtered derivative, so all six components share one cutoff."""

    def __init__(self, min_cutoff=None, beta=None, d_cutoff=None):
        self.min_cutoff = FILTER_MIN_CUTOFF if min_cutoff is None else min_cutoff
        self.beta = FILTER_BETA if beta is None else beta
        self.d_cutoff = FILTER_D_CUTOFF if d_cutoff is None else d_cutoff
        self.y = None

    def reset(self):
        self.y = None

    def __call__(self, x, dt):
        """x: (22, 6) raw 6D of one inference; dt: seconds since the previous one (ignored at a reset)."""
        x = np.asarray(x, float).reshape(22, 6)
        if self.y is None:
            self.y = x.copy()
            self.dx = np.zeros_like(x)
            self.speed = np.zeros(22)
            return self.y.copy()
        ad = one_euro_alpha(self.d_cutoff, dt)
        self.dx = self.dx + ad * ((x - self.y) / dt - self.dx)
        speed = np.linalg.norm(self.dx, axis=1, keepdims=True)
        self.speed = speed[:, 0]
        a = 1.0 / (1.0 + 1.0 / (2.0 * math.pi * (self.min_cutoff + self.beta * speed) * dt))
        self.y = self.y + a * (x - self.y)
        return self.y.copy()


# ---- synthetic tracking (for the reference vectors) ----------------------------------------------

def _pose(pos, R, flags=0xF):
    return (np.asarray(pos, float), mat_to_quat(R), flags)


def synthetic_stream(n=420, eye_height=1.72):
    """Standing, then walking a circle, with a stall gap, a grid jump and hand dropouts.

    Returns a list of samples (dicts like poser_shm::Sample) and notes on where things happen.
    """
    out = []
    grid0 = 1_000_000
    jump_at, stall_at = 250, 330
    grid = grid0
    for i in range(n):
        t = i / 60.0
        if i < 150:  # standing, looking around, small sway, hands in front
            yaw = 0.4 * math.sin(0.7 * t)
            pitch = -0.15 + 0.1 * math.sin(1.3 * t)
            head_p = np.array([0.1 + 0.02 * math.sin(0.9 * t), eye_height + 0.01 * math.sin(2.1 * t), -0.2])
            swing = 0.05 * math.sin(1.1 * t)
            stride = 0.0
        else:  # walking a 1.5 m circle at 1.1 m/s, bobbing, arms swinging
            tw = t - 150 / 60.0
            ang = 1.1 / 1.5 * tw
            centre = np.array([0.1, 0.0, -0.2 + 1.5])
            head_p = centre + np.array([1.5 * math.sin(ang), eye_height + 0.03 * math.sin(2 * math.pi * 1.8 * tw),
                                        -1.5 * math.cos(ang)])
            yaw = -ang - math.pi / 2  # facing along the circle
            pitch = -0.2
            swing = 0.0
            stride = math.sin(math.pi * 1.8 * tw)
        Rh = rot_y(yaw) @ rot_x(pitch) @ rot_z(0.03 * math.sin(1.7 * t))
        Ry = rot_y(yaw)
        poses = [_pose(head_p, Rh)]
        grips = []
        for h, side in ((0, -1.0), (1, 1.0)):
            fwd = (-0.25 + swing) if stride == 0.0 else (-0.05 + 0.2 * stride * side)
            off = np.array([0.22 * side, -0.72 + 0.03 * stride * side, fwd])
            Rg = Ry @ rot_x(-0.6 + 0.3 * stride * side) @ rot_z(0.2 * side)
            grips.append(_pose(head_p + Ry @ off, Rg))
        if i < 12:  # right controller not on yet: rest fallback
            grips[1] = (np.zeros(3), np.array([0, 0, 0, 1.0]), 0)
        if 300 <= i < 320:  # left lost tracking: held
            grips[0] = (np.zeros(3), np.array([0, 0, 0, 1.0]), 0)
        poses += grips
        poses += [poses[1], poses[2]]  # aim = grip (unused by the server)
        flags = SAMPLE_GAP if i == 0 else 0
        if i == jump_at:
            grid += 7  # samples lost: a grid jump without the flag
        if i == stall_at:
            grid += 30
            flags = SAMPLE_GAP
        out.append(dict(time=grid * 50_000_000 // 3, grid=grid, flags=flags, pose=poses))
        grid += 1
    notes = dict(jump_at=jump_at, stall_at=stall_at)
    return out, notes
