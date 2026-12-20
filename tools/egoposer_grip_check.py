#!/usr/bin/env python3
"""Validates the grip -> wrist mapping through the whole poser pipeline (docs/egoposer.md "Grip -> wrist").

For known SMPL-H postures (the template body, arms hanging, forward, raised, to the sides), the
controllers such a person holds are the inverse of the mapping (bake_grip in egoposer_export.py):
R_grip = R_wrist C^T, p_grip = p_wrist - R_wrist O; the head likewise from joint 15 and the eyes.
Those STAGE samples go through the feature builder and the network (tools/egoposer_features.py,
the twin of the server's), and EgoPoser's predicted wrists are compared with the true ones.

The baseline is EgoPoser fed the exact wrist joints (grips = the wrist poses, identity mapping):
its own error for the posture. The check passes when the prediction through the mapping matches
that baseline within 2 mm (the conversion chain adds no error) and reports where EgoPoser's own
wrist error exceeds 5 cm. Feeding the controllers through the inverse is only as good as the
mapping's derivation (the posture is the ground truth; the grip a real hand holds is the spec's
definition applied to the template hand): this checks the pipeline end to end, not the anatomy.
With --before it also feeds the same controllers through the first-guess mapping that bake_grip
replaced (C from the axis definitions alone, O 8 cm along the forearm), for the before/after
comparison.

Usage: python3 -I tools/egoposer_grip_check.py [--data DIR] [--before]   (needs torch and numpy)
"""
import argparse
import copy
import math
import os
import sys

import numpy as np
import torch

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import egoposer_export as ex  # noqa: E402
import egoposer_features as ef  # noqa: E402

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LIMIT = 0.05      # m: EgoPoser's normal wrist error
CHAIN_LIMIT = 0.002  # m: the mapping against the exact-input baseline
# The first-guess mapping (until 2026-12-20), for --before.
FIRST_GUESS_C = [np.array([[0, -1, 0], [-1, 0, 0], [0, 0, -1]], float),
                 np.array([[0, 1, 0], [1, 0, 0], [0, 0, -1]], float)]
FIRST_GUESS_O = [np.array([-0.08, 0.0, 0.0]), np.array([0.08, 0.0, 0.0])]

D = math.radians


def postures():
    """Local rotations of joints 0-21 (canonical frames), keyed by name. Left arm at rest = +x."""
    I = np.eye(3)
    out = {}
    hang = [I] * 22
    hang[16], hang[17] = ef.rot_z(D(-65)), ef.rot_z(D(65))   # upper arms down
    hang[18], hang[19] = ef.rot_y(D(-20)), ef.rot_y(D(20))   # elbows slightly bent forward
    out['arms hanging'] = hang
    fwd = list(hang)
    fwd[16], fwd[17] = ef.rot_y(D(-80)), ef.rot_y(D(80))     # upper arms forward
    fwd[18], fwd[19] = ef.rot_x(D(-90)), ef.rot_x(D(-90))    # forearms turned thumb-up (x-mirror keeps rot_x)
    out['arms forward'] = fwd
    up = list(hang)
    up[16], up[17] = ef.rot_y(D(-75)) @ ef.rot_z(D(55)), ef.rot_y(D(75)) @ ef.rot_z(D(-55))  # raised in front
    up[18], up[19] = ef.rot_y(D(-25)) @ ef.rot_x(D(-90)), ef.rot_y(D(25)) @ ef.rot_x(D(-90))
    out['arms raised'] = up
    side = list(hang)
    side[16], side[17] = ef.rot_z(D(-10)), ef.rot_z(D(10))   # out to the sides
    side[18], side[19] = ef.rot_y(D(-15)), ef.rot_y(D(15))
    side[20], side[21] = ef.rot_z(D(-15)), ef.rot_z(D(15))   # wrists bent down a little
    out['arms to sides'] = side
    look = list(fwd)
    look[12], look[15] = ef.rot_x(D(15)), ef.rot_x(D(30))    # arms forward, looking down
    out['fwd, look down'] = look
    return out


def fk(rest, local):
    """Canonical-frame globals and positions, soles at y 0, template metres."""
    G = [None] * 22
    P = np.zeros((22, 3))
    for i in range(22):
        p = rest.parent[i]
        if p < 0:
            G[i], P[i] = local[i], rest.joint[i]
        else:
            G[i] = G[p] @ local[i]
            P[i] = P[p] + G[p] @ (rest.joint[i] - rest.joint[p])
    P[:, 1] -= rest.sole_y
    return G, P


def samples_for(rest, G, P, scale, n=120, exact=False):
    """The tracked poses (STAGE, player metric) of the posture, facing -Z, with a little sway."""
    A = ef.rot_y(math.pi)  # canonical (facing +z) -> STAGE (facing -Z)
    out = []
    for i in range(n):
        t = i / 60.0
        sway = np.array([0.004 * math.sin(0.9 * t), 0.002 * math.sin(2.1 * t), 0.003 * math.sin(0.6 * t)])
        R15 = G[15]
        poses = [ef._pose(A @ (P[15] + sway - R15 @ rest.o_head) / scale, A @ R15 @ ef.HEAD_AXES)]
        for h, j in ((0, 20), (1, 21)):
            Rw = G[j]
            if exact:  # the wrist joint itself (fed through the identity mapping)
                poses.append(ef._pose(A @ (P[j] + sway) / scale, A @ Rw))
            else:
                poses.append(ef._pose(A @ (P[j] + sway - Rw @ rest.grip_off[h]) / scale, A @ Rw @ rest.grip_rot[h].T))
        poses += [poses[1], poses[2]]
        out.append(dict(time=i, grid=1000 + i, flags=ef.SAMPLE_GAP if i == 0 else 0, pose=poses))
    return out, (A @ (P[20] + sway)) / scale, (A @ (P[21] + sway)) / scale, (A @ (P + sway).T).T / scale


def predict(net, rest, samples, eye):
    b = ef.Builder()
    for s in samples:
        b.push(s)
    raw, feat, p_head, s, flags, m = b.window(rest, eye)
    with torch.no_grad():
        root, pose = ex.forward_features(net, feat)
    return ef.body(root, pose, rest, p_head, s)[2]


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--data', default=os.path.join(REPO, 'data'))
    ap.add_argument('--before', action='store_true', help='also run the first-guess mapping')
    a = ap.parse_args()
    rest = ex.bake_rest(os.path.join(a.data, 'smplh', 'male', 'model.npz'))
    state = torch.load(os.path.join(a.data, 'egoposer', 'egoposer.pth'), map_location='cpu', weights_only=True)
    if 'params' in state:
        state = state['params']
    torch.set_grad_enabled(False)
    net = ex.build_net(state)
    old = copy.copy(rest)
    old.grip_rot = np.array(FIRST_GUESS_C)
    old.grip_off = np.array(FIRST_GUESS_O)
    ident = copy.copy(rest)
    ident.grip_rot = np.array([np.eye(3)] * 2)
    ident.grip_off = np.zeros((2, 3))

    worst = 0.0
    for player_eye in (rest.eye_height, 1.50):
        scale = ef.scale_for(rest, player_eye)
        print(f'player eye height {player_eye:.3f} m (scale {scale:.3f})')
        for name, local in postures().items():
            G, P = fk(rest, local)
            samples, wl, wr, truth = samples_for(rest, G, P, scale)
            base = predict(net, ident, samples_for(rest, G, P, scale, exact=True)[0], player_eye)
            line = f'  {name:15s} | exact wrists L {np.linalg.norm(base[20] - wl) * 100:4.1f} ' \
                   f'R {np.linalg.norm(base[21] - wr) * 100:4.1f} cm'
            own = max(np.linalg.norm(base[20] - wl), np.linalg.norm(base[21] - wr))
            if own > LIMIT:
                line += ' (EgoPoser > 5 cm)'
            for label, r in (('derived', rest), ('first guess', old)) if a.before else (('derived', rest),):
                pos = predict(net, r, samples, player_eye)
                el, er = np.linalg.norm(pos[20] - wl), np.linalg.norm(pos[21] - wr)
                mpjpe = np.linalg.norm(pos - truth, axis=1).mean()
                feet = min(pos[10][1], pos[11][1]) - min(truth[10][1], truth[11][1])
                line += f' | {label}: wrists L {el * 100:4.1f} R {er * 100:4.1f} cm, MPJPE {mpjpe * 100:4.1f} cm, ' \
                        f'feet {feet * 100:+4.1f} cm'
                if r is rest:
                    worst = max(worst, np.abs(pos - base).max())
            print(line)
    print(f'derived mapping against the exact-input baseline: max {worst * 1000:.2f} mm '
          f'(limit {CHAIN_LIMIT * 1000:.0f} mm)')
    if worst > CHAIN_LIMIT:
        sys.exit('FAIL: the grip mapping does not reproduce the exact wrist inputs')
    print('PASS')


if __name__ == '__main__':
    main()
