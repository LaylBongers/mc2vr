#!/usr/bin/env python3
"""Derives the poser server's temporal filter parameters from measurement (docs/poser_server.md "Temporal filter").

EgoPoser fed smooth synthetic tracking gives a smooth body; its frame-to-frame jitter comes from the
tracking noise in its input (the velocity features difference it). So each synthetic stream is run
twice through the feature builder and the network (tools/egoposer_features.py, the server's twin):
clean, and with the published Lighthouse sample-to-sample noise added. The clean run's output is the
reference the filter should recover from the noisy one.

Streams (60 Hz, 10 s after the 80-frame warm-up, player eye height 1.70 m):
  stand  quiet standing: postural sway of the head (0.3-0.8 cm, 0.2-0.7 Hz) and of the hands;
  walk   walking a 1.5 m circle at 1.1 m/s, head bob, arms swinging (tools/egoposer_features.py's
         synthetic_stream motion);
  reach  arms raised forward and overhead and lowered (0.4 Hz), head turning +-45 deg (0.2 Hz),
         a crouch of 0.3 m (0.15 Hz).
Noise (Niehorster, Li & Lappe 2017, i-Perception 8(3), HTC Vive at 90 Hz: sample-to-sample RMS
"below 0.02 cm and 0.02 deg in all cases"): white, per axis, sigma = that bound / sqrt(2), on the
head and both grips independently.

Filter: the one-euro filter (Casiez et al. CHI 2012) on each joint's 6D output (ef.OneEuro6D), the
form and representation the EgoPoser repo uses (model_egoposer.py one_euro_filter on the predicted
6D rotations, then Gram-Schmidt), d_cutoff 1 Hz (Casiez's default). Its two parameters, as Casiez
et al. tune them (min_cutoff against jitter at rest, beta against lag in motion):
  min_cutoff  the frequency above which the standing output is noise-dominated: the lowest frequency
              where the power spectrum of the noise-driven output (noisy minus clean) reaches that of
              the clean output (Welch, 256-sample Hann segments, the 132 6D components averaged), the
              cutoff criterion of residual analysis (Winter, Biomechanics and Motor Control of Human
              Movement, ch. 2);
  beta        the cutoff reaches 6 Hz, Winter's cutoff for gait kinematics, at the walking stream's
              median joint speed (the filter's own speed estimate, the norm of the smoothed 6D
              derivative, on the clean output, with these parameters: a fixed point): walking motion
              is passed, not smoothed.
A least-squares fit against the clean output is not used: any causal filter's lag in motion costs
more RMS error than the published tracker noise does (the optimum is no filtering), while the lag
reaches only the inner body (the head, hands and planted feet are pinned to this frame's data).

Reported per stream: jitter (mean frame-to-frame rotation change over the 22 joints, deg per
inference) of the clean, noisy and filtered noisy outputs; the noise jitter (the same of the noise
alone: the rotation from the clean output to the noisy one, filtered: F(noisy) to F(clean)) raw and
filtered, overall and for the pelvis; the filter's lag on the clean output (the time shift that best
aligns filtered and clean, ms).

Writes build/data/egoposer/filter_streams.bin (the noisy and clean sample streams and the fit's numbers)
for tools/test/test_poser.cpp, which runs them through the C++ server path and checks the bounds.

Usage: python3 -I tools/egoposer_filter_fit.py [--data DIR] [--out DIR]   (needs torch and numpy; ~2 min)
"""
import argparse
import math
import os
import struct
import sys

import numpy as np
import torch

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import egoposer_export as ex  # noqa: E402
import egoposer_features as ef  # noqa: E402

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EYE = 1.70
WARM = ef.T          # samples before the window is full (not measured)
N = 600              # measured samples per stream (10 s)
NOISE_POS = 0.0002 / math.sqrt(2.0)            # m per axis
NOISE_ROT = math.radians(0.02) / math.sqrt(2.0)  # rad per axis
DT = ef.SAMPLE_DT
STREAMS = ('stand', 'walk', 'reach')
WINTER_GAIT_HZ = 6.0  # Winter's low-pass cutoff for gait kinematics


def motion(kind, t):
    """Head position, head rotation, per-hand offset (head yaw frame) and grip rotation (STAGE)."""
    if kind == 'stand':
        yaw = 0.02 * math.sin(2 * math.pi * 0.21 * t)
        pitch = -0.15 + 0.015 * math.sin(2 * math.pi * 0.37 * t)
        head = np.array([0.008 * math.sin(2 * math.pi * 0.23 * t), EYE + 0.003 * math.sin(2 * math.pi * 0.71 * t),
                         0.005 * math.sin(2 * math.pi * 0.31 * t + 1.0)])
        Rh = ef.rot_y(yaw) @ ef.rot_x(pitch) @ ef.rot_z(0.01 * math.sin(2 * math.pi * 0.43 * t))
        hands = []
        for h, side in ((0, -1.0), (1, 1.0)):
            off = np.array([0.22 * side, -0.66 + 0.004 * math.sin(2 * math.pi * 0.5 * t + h),
                            -0.12 + 0.01 * math.sin(2 * math.pi * 0.29 * t + 2 * h)])
            hands.append((off, ef.rot_x(-1.0 + 0.02 * math.sin(2 * math.pi * 0.33 * t)) @ ef.rot_z(0.2 * side)))
        return head, Rh, ef.rot_y(yaw), hands
    if kind == 'walk':
        ang = 1.1 / 1.5 * t
        head = np.array([1.5 * math.sin(ang), EYE + 0.03 * math.sin(2 * math.pi * 1.8 * t), 1.5 - 1.5 * math.cos(ang)])
        yaw = -ang - math.pi / 2
        Ry = ef.rot_y(yaw)
        Rh = Ry @ ef.rot_x(-0.2) @ ef.rot_z(0.03 * math.sin(1.7 * t))
        stride = math.sin(math.pi * 1.8 * t)
        hands = []
        for h, side in ((0, -1.0), (1, 1.0)):
            off = np.array([0.22 * side, -0.72 + 0.03 * stride * side, -0.05 + 0.2 * stride * side])
            hands.append((off, ef.rot_x(-0.6 + 0.3 * stride * side) @ ef.rot_z(0.2 * side)))
        return head, Rh, Ry, hands
    # reach
    yaw = 0.8 * math.sin(2 * math.pi * 0.2 * t)
    crouch = 0.15 * (1 - math.cos(2 * math.pi * 0.15 * t))
    head = np.array([0.0, EYE - crouch, 0.05 * math.sin(2 * math.pi * 0.15 * t)])
    Ry = ef.rot_y(yaw)
    Rh = Ry @ ef.rot_x(-0.1 - 0.2 * crouch)
    u = 0.5 * (1 - math.cos(2 * math.pi * 0.4 * t))  # 0 hanging .. 1 overhead
    hands = []
    for h, side in ((0, -1.0), (1, 1.0)):
        a = math.pi * 0.9 * u  # the arm's elevation from hanging, forward
        off = np.array([0.2 * side, -0.25 - 0.45 * math.cos(a), -0.12 - 0.5 * math.sin(a)])
        hands.append((off, ef.rot_x(-1.0 + 1.6 * u) @ ef.rot_z(0.2 * side)))
    return head, Rh, Ry, hands


def stream(kind, noisy, seed):
    rng = np.random.default_rng(seed)
    out = []
    for i in range(WARM + N):
        t = i * DT
        head, Rh, Ry, hands = motion(kind, t)
        poses = []
        p_head = head
        for j in range(3):
            if j == 0:
                p, R = head, Rh
            else:
                off, Rg = hands[j - 1]
                p, R = p_head + Ry @ off, Ry @ Rg
            if noisy:
                p = p + rng.normal(0.0, NOISE_POS, 3)
                R = R @ ef.rot_x(rng.normal(0.0, NOISE_ROT)) @ ef.rot_y(rng.normal(0.0, NOISE_ROT)) @ \
                    ef.rot_z(rng.normal(0.0, NOISE_ROT))
            poses.append(ef._pose(p, R))
        poses += [poses[1], poses[2]]
        grid = 5_000_000 + i
        out.append(dict(time=grid * 50_000_000 // 3, grid=grid, flags=ef.SAMPLE_GAP if i == 0 else 0, pose=poses))
    return out


def outputs(net, rest, samples):
    """The network's raw 6D per inference (N, 22, 6), for the measured samples."""
    b = ef.Builder()
    E = []
    for i, s in enumerate(samples):
        b.push(s)
        if i < WARM:
            continue
        _, feat, _, _, _, _ = b.window(rest, EYE)
        root, pose = ex.forward_features(net, feat)
        E.append(np.concatenate([root, pose]).reshape(22, 6))
    return np.array(E, float)


def filtered(E, min_cutoff, beta):
    f = ef.OneEuro6D(min_cutoff, beta)
    return np.array([f(e, DT) for e in E])


def rotations(E):
    """(n, 22, 6) -> (n, 22, 3, 3), Gram-Schmidt (the server's decode6d)."""
    a = E[..., 0:3] / np.linalg.norm(E[..., 0:3], axis=-1, keepdims=True)
    b = E[..., 3:6] - a * np.sum(a * E[..., 3:6], axis=-1, keepdims=True)
    b /= np.linalg.norm(b, axis=-1, keepdims=True)
    return np.stack([a, b, np.cross(a, b)], axis=-1)


def angle(Ra, Rb):
    """Rotation angle between matching rotations, radians."""
    tr = np.einsum('...ij,...ij->...', Ra, Rb)
    return np.arccos(np.clip((tr - 1.0) / 2.0, -1.0, 1.0))


def jitter(R):
    """Mean frame-to-frame rotation change over the joints, deg per inference."""
    return float(np.degrees(angle(R[1:], R[:-1])).mean())


def pelvis_jitter(R):
    return float(np.degrees(angle(R[1:, 0], R[:-1, 0])).mean())


def noise_jitter(Rn, Rc):
    """Jitter of the noise alone: the mean frame-to-frame change of the rotation from Rc to Rn, deg."""
    D = np.einsum('...ji,...jk->...ik', Rc, Rn)  # Rc^T Rn
    return jitter(D)


def spectrum(E):
    """Welch power spectrum of the 6D outputs (n, 22, 6), the components averaged."""
    X = E.reshape(len(E), -1)
    X = X - X.mean(axis=0)
    n, w, total, count = 256, np.hanning(256), 0.0, 0
    for s in range(0, len(X) - n + 1, n // 2):
        total = total + np.mean(np.abs(np.fft.rfft(X[s:s + n] * w[:, None], axis=0)) ** 2, axis=1)
        count += 1
    return np.fft.rfftfreq(n, DT), total / count


def lag_ms(Ef, Ec):
    """The shift s (ms) minimising |Ef(t) - Ec(t - s)| (6D, all joints), linear interpolation of Ec."""
    best, best_s = None, 0.0
    t = np.arange(len(Ec)) * DT
    flat = Ec.reshape(len(Ec), -1)
    ff = Ef.reshape(len(Ef), -1)
    lo = int(round(0.2 / DT))  # skip the start (the filter's first value)
    for s in np.arange(0.0, 0.1001, 0.0005):
        ts = t[lo:] - s
        sh = np.stack([np.interp(ts, t, flat[:, k]) for k in range(flat.shape[1])], axis=1)
        e = float(np.mean((ff[lo:] - sh) ** 2))
        if best is None or e < best:
            best, best_s = e, s
    return best_s * 1000.0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--data', default=os.path.join(REPO, 'data'), help='the licensed inputs')
    ap.add_argument('--out', default=os.path.join(REPO, 'build', 'data', 'egoposer'), help='where filter_streams.bin goes')
    a = ap.parse_args()
    ckpt = os.path.join(a.data, 'egoposer', 'egoposer.pth')
    npz = os.path.join(a.data, 'smplh', 'male', 'model.npz')
    torch.set_grad_enabled(False)
    state = torch.load(ckpt, map_location='cpu', weights_only=True)
    state = state.get('params', state)
    net = ex.build_net(state)
    net.load_state_dict(dict(zip(net.state_dict().keys(), state.values())))
    net.eval()
    rest = ex.bake_rest(npz)

    data = {}
    for k, kind in enumerate(STREAMS):
        clean, noisy = stream(kind, False, 100 + k), stream(kind, True, 100 + k)
        data[kind] = dict(clean=clean, noisy=noisy, Ec=outputs(net, rest, clean), En=outputs(net, rest, noisy))
        d = data[kind]
        d['Rc'] = rotations(d['Ec'])
        d['Rn'] = rotations(d['En'])
        speed = np.linalg.norm(np.diff(d['Ec'], axis=0) / DT, axis=2)
        print(f'{kind:5s}: jitter clean {jitter(d["Rc"]):.4f} noisy {jitter(d["Rn"]):.4f} deg/inference '
              f'(pelvis {pelvis_jitter(d["Rc"]):.4f} / {pelvis_jitter(d["Rn"]):.4f}); '
              f'{noise_jitter(d["Rn"], d["Rc"]):.4f} deg noise jitter; clean 6D speed per joint median {np.median(speed):.3f} '
              f'p90 {np.percentile(speed, 90):.3f} max {speed.max():.2f} /s')

    st = data['stand']
    f, p_signal = spectrum(st['Ec'])
    _, p_noise = spectrum(st['En'] - st['Ec'])
    k = next(i for i in range(1, len(f)) if p_noise[i] >= p_signal[i])
    fc = float(f[k])
    # The speed estimate depends on the filter's own output (Casiez: the derivative of x against the
    # previous filtered value), so beta is the fixed point of beta = (6 Hz - min_cutoff) / median speed.
    beta, walk_speed = 0.0, 0.0
    for _ in range(50):
        walk = ef.OneEuro6D(fc, beta)
        speeds = []
        for e in data['walk']['Ec']:
            walk(e, DT)
            speeds.append(walk.speed)
        walk_speed = float(np.median(np.array(speeds[int(round(0.5 / DT)):])))
        nxt = (WINTER_GAIT_HZ - fc) / walk_speed
        if abs(nxt - beta) < 1e-4:
            beta = nxt
            break
        beta = nxt
    print(f'min_cutoff {fc:.3f} Hz (standing output noise-dominated from there); walking median 6D speed '
          f'{walk_speed:.3f} /s -> beta {beta:.3f} (cutoff {WINTER_GAIT_HZ:.0f} Hz at that speed)')

    rows = []
    for k in STREAMS:
        d = data[k]
        Fn, Fc = filtered(d['En'], fc, beta), filtered(d['Ec'], fc, beta)
        Rf, Rfc = rotations(Fn), rotations(Fc)
        row = dict(clean=jitter(d['Rc']), raw=jitter(d['Rn']), filt=jitter(Rf),
                   noise_raw=noise_jitter(d['Rn'], d['Rc']), noise_filt=noise_jitter(Rf, Rfc),
                   pel_raw=noise_jitter(d['Rn'][:, :1], d['Rc'][:, :1]), pel_filt=noise_jitter(Rf[:, :1], Rfc[:, :1]),
                   lag=lag_ms(Fc, d['Ec']))
        rows.append(row)
        print(f'{k:5s}: jitter clean {row["clean"]:.4f} noisy {row["raw"]:.4f} filtered {row["filt"]:.4f} deg | '
              f'noise jitter {row["noise_raw"]:.4f} -> {row["noise_filt"]:.4f} (x{row["noise_raw"] / row["noise_filt"]:.1f}),'
              f' pelvis {row["pel_raw"]:.4f} -> {row["pel_filt"]:.4f} | lag on clean {row["lag"]:.1f} ms')

    os.makedirs(a.out, exist_ok=True)
    out = os.path.join(a.out, 'filter_streams.bin')
    with open(out, 'wb') as f:
        f.write(struct.pack('<8sIIIfff', b'MC2EGOFL', 1, len(STREAMS), WARM + N, EYE, fc, beta))
        for k, row in zip(STREAMS, rows):
            f.write(struct.pack('<16s8f', k.encode(), row['clean'], row['raw'], row['filt'], row['noise_raw'],
                                row['noise_filt'], row['pel_raw'], row['pel_filt'], row['lag']))
            for s in data[k]['noisy'] + data[k]['clean']:
                f.write(ex.pack_sample(s))
    print(f'{out}: {len(STREAMS)} streams x 2 x {WARM + N} samples')


if __name__ == '__main__':
    main()
