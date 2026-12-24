#!/usr/bin/env python3
"""Export EgoPoser for the poser server (docs/poser_server.md "Files").

Reads (licensed, git-ignored, README "Full-body pose models"):
  data/egoposer/egoposer.pth      the published checkpoint (hands always visible)
  data/smplh/male/model.npz       the AMASS SMPL+H male body model
Writes (derived from them: same licences, never commit; generated, so under build/):
  build/data/egoposer/egoposer.weights  the network as flat float32 tensors
  build/data/egoposer/rest_joints.bin   the 22 SMPL-H rest joints, parents, eye midpoint, sole
                                        height, the grip -> wrist mapping
  build/data/egoposer/reference.bin     test vectors for tools/test/test_poser.cpp

Usage: python3 tools/egoposer_export.py [--data DIR] [--out DIR]   (needs torch and numpy)

File formats (little-endian; parsed by src/poser/files.cpp):

egoposer.weights
  0   char[8]  "MC2EGOWT"
  8   u32      version (1)
  12  u32      tensor count N
  16  u32      table offset (32)
  20  u32[3]   reserved
  32  N x 104-byte entries: char[64] name (NUL-padded, the state_dict key),
      u32 ndim, u32 shape[4], u32 reserved, u64 byte offset, u64 element count
  data: float32, row-major in torch's layout (Linear weight = [out, in]),
      each tensor 64-byte aligned

rest_joints.bin
  0   char[8]  "MC2SMPLJ"
  8   u32      version (2)
  12  u32      joints (22)
  16  i32[22]  parent (-1 for the pelvis)
  104 f32[22][3] rest joints J_regressor . v_template (betas 0), SMPL canonical frame
      (+x left, +y up, +z forward), metres
  368 f32[3]   eye midpoint (mean of SMPL-H vertices 2800 and 6260), same frame
  380 f32      sole height (lowest template vertex y)
  384 f32[2][3][3] grip -> wrist rotation C per hand (left, right), row-major:
      R_wrist = R_grip C (bake_grip)
  456 f32[2][3] the wrist joint's offset from the grip origin, wrist frame, metres

reference.bin
  0   char[8]  "MC2EGORF"
  8   u32      version (2)
  12  u32      samples S
  16  u32      cases C
  20  f32      player eye height the cases were built with
  24  u32[2]   reserved
  32  S x 184-byte poser_shm::Sample (src/common/poser_shm.hpp)
  then C cases:
      u32 sample index (0xFFFFFFFF: features only, not from the stream), u32 body flags,
      u32 real window frames, u32 reserved,
      f32 features[80][60]  (the net input after the spatial/temporal preprocessing)
      f32 root[6], f32 pose[126]  (the PyTorch forward pass)
      f32 global[22][9], f32 local[22][9] (row-major 3x3), f32 pos[22][3]  (FK, STAGE space)
      the same five after the temporal filter (ef.OneEuro6D over every sample's inference, restarted
      where the window's real frames don't reach back to the previous inference), for stream
      cases: f32 root[6], pose[126], global[22][9], local[22][9], pos[22][3] (zeros for the noise cases)
"""
import argparse
import os
import struct
import sys

import numpy as np
import torch

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import egoposer_features as ef  # noqa: E402
from egoposer_net import AvatarNet  # noqa: E402

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EYE_VERTICES = (2800, 6260)  # SMPL-H leye / reye (smplx vertex_ids['smplh'])
REFERENCE_EYE_HEIGHT = 1.72  # the synthetic player's standing eye height


def build_net(state):
    net = AvatarNet(input_dim=60, num_layer=3, embed_dim=256, nhead=8, spatial_normalization=True)
    mine = net.state_dict()
    # The repo loads by POSITION (param_strict: false zips the two orders), so
    # check that the checkpoint's order and shapes line up with the module's.
    if len(mine) != len(state):
        sys.exit(f'checkpoint has {len(state)} tensors, the network {len(mine)}')
    for (k_ck, v_ck), (k_net, v_net) in zip(state.items(), mine.items()):
        if tuple(v_ck.shape) != tuple(v_net.shape):
            sys.exit(f'position mismatch: {k_ck} {tuple(v_ck.shape)} vs {k_net} {tuple(v_net.shape)}')
        if k_ck != k_net:
            print(f'note: positional load maps {k_ck} -> {k_net}')
    net.load_state_dict({k: v for (k, _), v in zip(mine.items(), state.values())}, strict=True)
    net.eval()
    return net


def write_weights(path, state):
    names = list(state.keys())
    table = 32
    off = table + 104 * len(names)
    entries, blobs = [], []
    for name in names:
        t = state[name].detach().cpu().contiguous().to(torch.float32).numpy()
        off = (off + 63) & ~63
        shape = list(t.shape) + [0] * (4 - t.ndim)
        entries.append(struct.pack('<64sI4IIQQ', name.encode(), t.ndim, *shape, 0, off, t.size))
        blobs.append((off, t.astype('<f4').tobytes()))
        off += t.size * 4
    with open(path, 'wb') as f:
        f.write(struct.pack('<8sIII3I', b'MC2EGOWT', 1, len(names), table, 0, 0, 0))
        for e in entries:
            f.write(e)
        for o, b in blobs:
            f.write(b'\0' * (o - f.tell()))
            f.write(b)
    return off


# SMPL-H's hand joints (52-joint regressor): per hand the wrist, then index,
# middle, pinky, ring, thumb, three joints each (the base joint first).
HAND_JOINTS = ({'wrist': 20, 'index1': 22, 'middle1': 25, 'pinky1': 28, 'ring1': 31, 'thumb1': 34},
               {'wrist': 21, 'index1': 37, 'middle1': 40, 'pinky1': 43, 'ring1': 46, 'thumb1': 49})


def bake_grip(m, v, J52):
    """The OpenXR grip pose -> SMPL wrist joint mapping, per hand, from the template's hand.

    The grip (OpenXR 1.1 "Standard pose identifiers", docs/egoposer.md):
      origin: the palm centroid, at the surface of the palm;
      +X: the palm normal, away from the palm in the left hand, into it in the right;
      -Z: the axis of the tube the closed non-thumb fingers form, little finger to thumb;
      +Y = Z x X.
    On the template's flat T-pose hand (joint frame = canonical axes, palm down):
      palm normal: normal to the plane of the wrist -> middle-finger-base line and the knuckle
        line (pinky base -> index base), the side facing down (the template's palms face -y);
      tube axis: the fingers flex about their base joints, whose line is the knuckle line, so
        the tube they close into runs along it: pinky base -> index base, made orthogonal to X;
      palm centroid: the area centroid of the palm's surface: the faces skinned to the wrist
        joint (the palm without the fingers) whose vertex normals face the palm side.
    Returns C (rows: the grip's X, Y, Z in the wrist frame, so R_wrist = R_grip C), the
    offset O = wrist joint - palm centroid (wrist frame), and the knuckle line's obliquity.
    """
    f = m['f'].astype(np.int64)
    weights = m['weights']
    parent52 = m['kintree_table'][0]
    fn = np.cross(v[f[:, 1]] - v[f[:, 0]], v[f[:, 2]] - v[f[:, 0]])
    vn = np.zeros_like(v)
    for k in range(3):
        np.add.at(vn, f[:, k], fn)
    vn /= np.linalg.norm(vn, axis=1, keepdims=True)
    dominant = weights.argmax(axis=1)
    C, O, oblique = [], [], []
    for side, h in enumerate(HAND_JOINTS):
        wr = h['wrist']
        for n in ('index1', 'middle1', 'pinky1', 'ring1', 'thumb1'):
            if parent52[h[n]] != wr:
                sys.exit(f'unexpected SMPL-H hand hierarchy: joint {h[n]} parent {parent52[h[n]]}')
        finger = J52[h['middle1']] - J52[wr]
        knuckles = J52[h['index1']] - J52[h['pinky1']]
        palm = np.cross(finger, knuckles)
        palm /= np.linalg.norm(palm)
        if palm[1] > 0:
            palm = -palm
        if palm[1] > -0.9:
            sys.exit(f'the template palm {side} does not face down ({palm})')
        x = palm if side == 0 else -palm
        tube = knuckles - x * (knuckles @ x)
        tube /= np.linalg.norm(tube)
        z = -tube
        y = np.cross(z, x)
        C.append(np.stack([x, y, z]))
        sel = (dominant == wr) & (vn @ palm > 0.5)
        faces = sel[f].all(axis=1)
        area = 0.5 * np.linalg.norm(fn[faces], axis=1)
        centroid = (v[f[faces]].mean(axis=1) * area[:, None]).sum(axis=0) / area.sum()
        O.append(J52[wr] - centroid)
        fdir = finger - palm * (finger @ palm)
        oblique.append(float(np.degrees(np.arccos(abs(tube @ fdir) / np.linalg.norm(fdir)))))
    return np.array(C), np.array(O), oblique


def bake_rest(npz_path):
    m = np.load(npz_path, allow_pickle=True)
    v = m['v_template'].astype(np.float64)
    J52 = m['J_regressor'].astype(np.float64) @ v
    J = J52[:22]
    parent = m['kintree_table'][0][:22].astype(np.int64)
    parent[0] = -1
    expected = [-1, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 9, 9, 12, 13, 14, 16, 17, 18, 19]
    if list(parent) != expected:
        sys.exit(f'unexpected SMPL-H parents {list(parent)}')
    eye = v[list(EYE_VERTICES)].mean(axis=0)
    sole = float(v[:, 1].min())
    C, O, oblique = bake_grip(m, v, J52)
    for side in range(2):
        print(f'grip -> wrist {"LR"[side]}: C rows {np.round(C[side], 4).tolist()}, O {np.round(O[side], 4).tolist()} m, '
              f'tube {90 - oblique[side]:.1f} deg off the finger-perpendicular')
    return ef.Rest(parent, J, eye, sole, C, O)


def write_rest(path, rest):
    with open(path, 'wb') as f:
        f.write(struct.pack('<8sII', b'MC2SMPLJ', 2, 22))
        f.write(struct.pack('<22i', *[int(p) for p in rest.parent]))
        f.write(rest.joint.astype('<f4').tobytes())
        f.write(rest.eye_mid.astype('<f4').tobytes())
        f.write(struct.pack('<f', rest.sole_y))
        f.write(rest.grip_rot.astype('<f4').tobytes())
        f.write(rest.grip_off.astype('<f4').tobytes())
    # Round-trip through float32, as the server sees it.
    with open(path, 'rb') as f:
        b = f.read()
    J = np.frombuffer(b, '<f4', 66, 104).reshape(22, 3).astype(np.float64)
    eye = np.frombuffer(b, '<f4', 3, 368).astype(np.float64)
    sole = float(np.frombuffer(b, '<f4', 1, 380)[0])
    C = np.frombuffer(b, '<f4', 18, 384).reshape(2, 3, 3).astype(np.float64)
    O = np.frombuffer(b, '<f4', 6, 456).reshape(2, 3).astype(np.float64)
    assert len(b) == 480
    return ef.Rest(rest.parent, J, eye, sole, C, O)


def forward_features(net, feat):
    """The network from the embedding on, given the preprocessed 80x60 window (what the C++ runs)."""
    x = torch.from_numpy(feat.astype(np.float32))[None]
    xf = net.linear_embedding(x[:, 40:])
    xs = net.linear_embedding(x[:, ::2])
    h = net.transformer_encoder((xf + xs).permute(1, 0, 2)).permute(1, 0, 2)[:, -1]
    return net.global_orientation_decoder(h)[0].numpy(), net.joint_rotation_decoder(h)[0].numpy()


def forward_repo(net, raw):
    """The repo's own AvatarNet.forward from the raw 54 features (it preprocesses itself)."""
    x = {'sparse_input': torch.from_numpy(raw.astype(np.float32))[None].clone(),
         'fov_l': torch.ones(1, 80, dtype=torch.bool), 'fov_r': torch.ones(1, 80, dtype=torch.bool)}
    out = net(x)
    return out['root_orient'][0].numpy(), out['pose_body'][0].numpy()


def pack_sample(s):
    b = struct.pack('<qqII', s['time'], s['grid'], s['flags'], 0)
    for pos, q, fl in s['pose']:
        b += struct.pack('<3f4fI', *[float(v) for v in pos], *[float(v) for v in q], fl)
    assert len(b) == 184
    return b


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--data', default=os.path.join(REPO, 'data'), help='the licensed inputs')
    ap.add_argument('--out', default=os.path.join(REPO, 'build', 'data', 'egoposer'), help='the exported files')
    a = ap.parse_args()
    ckpt = os.path.join(a.data, 'egoposer', 'egoposer.pth')
    npz = os.path.join(a.data, 'smplh', 'male', 'model.npz')
    for p in (ckpt, npz):
        if not os.path.isfile(p):
            sys.exit(f'missing {p} (download steps: README.md "Full-body pose models")')
    out_dir = a.out
    os.makedirs(out_dir, exist_ok=True)

    state = torch.load(ckpt, map_location='cpu', weights_only=True)
    if 'params' in state:
        state = state['params']
    torch.set_grad_enabled(False)
    net = build_net(state)
    end = write_weights(os.path.join(out_dir, 'egoposer.weights'), net.state_dict())
    print(f'egoposer.weights: {len(state)} tensors, {sum(v.numel() for v in state.values())} floats, {end} bytes')

    rest = write_rest(os.path.join(out_dir, 'rest_joints.bin'), bake_rest(npz))
    print(f'rest_joints.bin: eye height {rest.eye_height:.4f} m, head joint height {rest.head_height:.4f} m, '
          f'o_head {np.round(rest.o_head, 4).tolist()}')

    # Reference vectors: the synthetic stream through the feature builder, at chosen samples.
    torch.manual_seed(0)
    samples, notes = ef.synthetic_stream(eye_height=REFERENCE_EYE_HEIGHT)
    picks = {0, 5, 11, 12, 79, 80, 81, 149, 200, notes['jump_at'], notes['jump_at'] + 3, 305, 319,
             notes['stall_at'], notes['stall_at'] + 1, notes['stall_at'] + 85, len(samples) - 1}
    b = ef.Builder()
    cases = []
    worst_repo = 0.0
    filt = ef.OneEuro6D()
    filtered_grid = None
    for i, s in enumerate(samples):
        b.push(s)
        raw, feat, p_head, scale, flags, m = b.window(rest, REFERENCE_EYE_HEIGHT)
        root, pose = forward_features(net, feat)
        # the server's temporal filter, on every sample's inference (the server infers each one when
        # they arrive one per batch, as in mc2vr_poser_link_test)
        steps = s['grid'] - filtered_grid if filtered_grid is not None else 0
        if not (filtered_grid is not None and steps > 0 and m > steps):
            filt.reset()
        fout = filt(np.concatenate([root, pose]), steps / 60.0).reshape(-1).astype(np.float32)
        filtered_grid = s['grid']
        if i not in picks:
            continue
        r2, p2 = forward_repo(net, raw)
        worst_repo = max(worst_repo, float(np.abs(root - r2).max()), float(np.abs(pose - p2).max()))
        glob, loc, pos = ef.body(root, pose, rest, p_head, scale)
        fglob, floc, fpos = ef.body(fout[:6].astype(np.float64), fout[6:].astype(np.float64), rest, p_head, scale)
        cases.append((i, flags, m, feat, root, pose, glob, loc, pos, fout[:6], fout[6:], fglob, floc, fpos))
    # Two windows of plain noise, to cover the net away from plausible inputs.
    for k in range(2):
        feat = torch.randn(80, 60, dtype=torch.float64).numpy() * (0.5 + k)
        root, pose = forward_features(net, feat)
        z = np.zeros((22, 3, 3))
        cases.append((0xFFFFFFFF, 0, 0, feat, root, pose, z, z, np.zeros((22, 3)), np.zeros(6), np.zeros(126), z, z,
                      np.zeros((22, 3))))
    print(f'repo forward (raw 54 features) vs ours (preprocessed 60): max |diff| {worst_repo:.2e}')
    if worst_repo > 1e-4:
        sys.exit('the feature preprocessing does not match AvatarNet.forward')

    with open(os.path.join(out_dir, 'reference.bin'), 'wb') as f:
        f.write(struct.pack('<8sIIIf2I', b'MC2EGORF', 2, len(samples), len(cases), REFERENCE_EYE_HEIGHT, 0, 0))
        for s in samples:
            f.write(pack_sample(s))
        for i, flags, m, *arrays in cases:
            f.write(struct.pack('<4I', i, flags, m, 0))
            for arr in arrays:
                f.write(np.asarray(arr, np.float64).astype('<f4').tobytes())
    hand = cases[-3]
    print(f'reference.bin: {len(samples)} samples, {len(cases)} cases; last case pelvis (STAGE) '
          f'{np.round(hand[8][0], 3).tolist()}, head joint {np.round(hand[8][15], 3).tolist()}')


if __name__ == '__main__':
    main()
