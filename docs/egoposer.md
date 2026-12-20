# EgoPoser model contract

The input/output contract and runtime needs of EgoPoser (`eth-siplab/EgoPoser`, MIT code; the paper is arXiv 2308.06493). This is what the poser server and its feature builder are written against ([poser_server.md](poser_server.md)). The plan it serves is [full_body.md](full_body.md). Facts come from the repo code. Where the paper disagrees, the code wins, because the weights were trained with it. "Ours" marks our own derivations and recommendations, which aren't in the repo.

## Checkpoints (`README.md`, `options/*.yaml`)

| file | config | hands | rate |
|---|---|---|---|
| `egoposer.pth` | `test_egoposer.yaml` | always visible (`full_hand_visibility: true`) | 60 Hz |
| `egoposer_handtracking.pth` | `test_egoposer_handtracking.yaml` | FoV-masked, 120°×120° | 60 Hz |
| `egoposer_30fps.pth` | `test_egoposer_hps.yaml` | always visible | see Temporal |

All three use `num_layer 3, embed_dim 256, nhead 8, input_dim 60, spatial_normalization true, shape_estimation false`. **We use `egoposer.pth`**, because controllers are always tracked.

## Conventions

- **World = AMASS world:** right-handed, **Z up**, metres, with the floor at z≈0 (`prepare_data.py`: SMPL-H `Jtr` with AMASS `trans`). Horizontal is xy (the network normalises `[...,36:38]`, which is x and y).
- **Body = SMPL-H mean-shape MALE.** `bm = bm_male` for every subject, and `betas` aren't passed (so they are 0) when the input positions are computed (`prepare_data.py`). The model has only ever seen mean-male proportions. Ours: scale the player's tracked positions uniformly so their standing eye height matches the template's. Baked: template eye midpoint 1.683 m, head joint 15 1.592 m above the soles ([poser_server.md](poser_server.md#feature-builder-srcposerfeaturescpp)).
- **Joint frames:** SMPL canonical rest is a T-pose, and every joint frame there is aligned with the body: **+x = body left, +y = up, +z = forward (facing)**. A standing AMASS subject's global rotations include a +90° turn about X (body Y-up into world Z-up) plus a yaw.
- **6D rotation = the first two COLUMNS** of R: `[R[:,0], R[:,1]]` (`utils_transform.matrot2sixd`). The same order is used for inputs and outputs.
- **Yaw is not normalised.** Rotations, and the velocities of positions, stay in world axes. Only positions are normalised (see Global position).

### OpenXR STAGE → model world (ours)

OpenXR: +X right, +Y up, −Z forward. Model: x right, y forward, z up.

- `W = [[1,0,0],[0,0,-1],[0,1,0]]`, and `p_A = W·p_X`.
- Head: SMPL head axes in view terms are x = left = −X_view, y = up, z = forward = −Z_view. So `R_A_head = W · R_X_view · diag(-1,1,-1)`. Check: an identity view gives head columns (−x, +z, +y) = (left, up, forward). ✓
- Wrists (SMPL joints 20 and 21). The anatomical axes at rest (T-pose, palms down):
  - Left: x = wrist→fingers, y = back of hand, z = thumb.
  - Right: x = fingers→wrist, y = back of hand, z = thumb.
- From the OpenXR grip pose (+X right for both hands, −Z along the handle from little finger to thumb, +Y = Z×X), a first guess is `R_A = W · R_X_grip · C`, with C given as rows:
  - Left: `C_L = [[0,-1,0],[-1,0,0],[0,0,-1]]`
  - Right: `C_R = [[0,1,0],[1,0,0],[0,0,-1]]`
  - Both have det +1. **OPEN:** verify visually, and expect a calibrated tilt, because the handle isn't perpendicular to the forearm.
- **Position offsets (OPEN).** The model's "head" is SMPL joint 15 (roughly mid-head or skull base, not the eyes). Its "hands" are the wrist joints 20 and 21, not the grip centre. Ours: `p_head15 = p_eyes + R_A_head·o_head` and `p_wrist = p_grip + R_A_grip·o_hand`. `o_head` is baked from the SMPL-H male template (J15 minus the midpoint of eye vertices 2800/6260): (−0.002, −0.091, −0.065) in the head frame. `o_hand` is estimated as 8 cm back along the forearm (OPEN: calibrate).

## Per-frame raw features (54), built by `prepare_data.py`

Tracked parts: head = J15, left hand = J20 (L_wrist), right hand = J21 (R_wrist). The order is always head, left, right. All quantities are in the world frame. `t` is a 60 Hz sample index. R is the joint's **global** rotation, and p is its world position.

| idx | content |
|---|---|
| 0–5 / 6–11 / 12–17 | 6D(R_t) for head / L / R |
| 18–23 / 24–29 / 30–35 | 6D(R_{t-1}ᵀ · R_t) for head / L / R (`torch.inverse(R[:-1]) @ R[1:]`, the body-frame increment) |
| 36–38 / 39–41 / 42–44 | p_t (x,y,z) for head / L / R |
| 45–47 / 48–50 / 51–53 | p_t − p_{t-1} for head / L / R (metres per 60 Hz frame, not divided by dt, world axes) |

## In-network preprocessing (`networks/egoposer.py`, `AvatarNet.forward`)

The feature builder can do all of this itself, so the exported net starts at the embedding.

1. **Spatial normalisation**, per frame: `h = x[t,36:38]`, and subtract h from `[36:38]`, `[39:41]` and `[42:44]`. After this the head xy is 0, hand xy is relative to the head (in world axes, not rotated by yaw), and every z stays absolute height. The velocities (45–53) and the rotations are untouched.
2. **Temporal deltas**, appended in the order head, L, R: `d_j[t] = x[t,pos_j_xy] − x[0,pos_j_xy]` (relative to window frame 0), computed **after** step 1. Features 54–59 = d_head (54,55), d_L (56,57), d_R (58,59). **d_head is therefore always 0.** The head's global trajectory reaches the net only through its velocity (45–47).
3. **FoV masking** (`input_masking`). Where `fov_l[t]` is false, zero idx 6–11, 24–29, 39–41 and 48–50. Where `fov_r[t]` is false, zero 12–17, 30–35, 42–44 and 51–53. The masking runs after step 2, so **the hand deltas 56–59 are not masked** (they still carry the real hand data). With `egoposer.pth` the flags are always true.
4. **SlowFast** with T = 80: `fast = x[40:80]` and `slow = x[0:80:2]`. **Both use the same `linear_embedding`** (60→256), and the results are added: token i = E(x[40+i]) + E(x[2i]), giving 40 tokens. `linear_embedding_fast` (60→128) exists in the state dict but is never used.
5. There is **no positional encoding**. Order information comes only from the slow/fast pairing and the deltas.

The `x['sparse_input']` tensor is modified in place, so clone it before export.

## Network

- `nn.TransformerEncoder(nn.TransformerEncoderLayer(256, nhead=8), num_layers=3)` with the torch defaults: `dim_feedforward 2048`, ReLU, `dropout 0.1` (off in eval), **post-norm** (`norm_first=False`), LayerNorm eps 1e-5, no final norm, sequence-first, no attention mask.
  - Per layer: `x = LN1(x + MHA(x))`, then `x = LN2(x + W2·relu(W1·x + b1) + b2)`.
  - MHA: `in_proj_weight [768,256]` (q,k,v stacked), head dim 32, scale 1/√32, softmax over 40 keys, then `out_proj`.
- Output: the **last token** `x[:, -1]` (fast frame 79 + slow frame 78) goes to two decoders:
  - `root_orient`: Linear(256,256) → ReLU → Linear(256,6)
  - `pose_body`: Linear(256,256) → ReLU → Linear(256,126)
  - The shape decoder is absent.
- Parameter count, computed from the layers: 4,134,148, about 16.5 MB of fp32 (the paper says 4.12M). About 0.16 GMAC per inference, matching the paper's 0.33 GFLOPs.
- Optimisation (ours): in layer 3 only the last token's query is needed, so its attention needs one query against 40 keys and values, and its FFN runs for one token. That saves about 2/3 of the layer.
- **Checkpoint loading.** `ModelBase.load_network`: the weights are under the key `params`. `param_strict: false` loads by **position** (it zips the old and new `state_dict` order) and ignores the names. Checked (`tools/egoposer_export.py`): `egoposer.pth` holds its 48 tensors in the module order with the same names and shapes, so the positional load equals a load by name.

## Outputs (`model_egoposer.py`, `test`)

- `root_orient` (6D) is the **global** pelvis rotation in the model world (Z up, including yaw).
- `pose_body` is 21×6D, the **local** rotations (relative to the parent) of SMPL joints 1–21. These are AMASS `poses[3:66]`.
- Decoding with `sixd2matrot`: col0 = a, col1 = b, col2 = a×b. It does **no** orthonormalisation (the repo then calls `matrot2aa`). Ours: Gram-Schmidt, as in `utils_transform.bgs`: `b1 = norm(a)`, `b2 = norm(b − (b1·b)b1)`, `b3 = b1×b2`.
- The output pose is the pose of the **newest frame** (window index 79). Training loss is on GT `[:, -1]`, aligned with input frame 79.
- **Global translation.** Run FK with the predicted rotations and the pelvis at the origin, then translate the whole body so FK(J15) equals the tracked head-joint position: `t_root = p_head_world − J15(pose)`.
- **SMPL-H joints 0–21 and their parents:**
  - 0 pelvis (−1), 1 L_hip (0), 2 R_hip (0), 3 spine1 (0), 4 L_knee (1), 5 R_knee (2), 6 spine2 (3), 7 L_ankle (4), 8 R_ankle (5), 9 spine3 (6), 10 L_foot (7), 11 R_foot (8).
  - 12 neck (9), 13 L_collar (9), 14 R_collar (9), 15 head (12), 16 L_shoulder (13), 17 R_shoulder (14), 18 L_elbow (16), 19 R_elbow (17), 20 L_wrist (18), 21 R_wrist (19).
  - Repo: `bm.kintree_table`. These are the standard SMPL-H values.
- **Body without the mesh.** Rest joints `J = J_regressor · v_template` from `support_data/body_models/smplh/male/model.npz` (the AMASS SMPL-H version, betas 0), with offsets `J[i] − J[parent(i)]`. That's 22 vec3s, baked offline (they derive from SMPL-H, so they fall under its licence). The DMPLs play no part in the joints.

## Normalisation and state

There are no mean/std files and no input scaling. The only normalisation is the spatial and temporal one in the forward pass. The net is stateless: each inference sees only its 80-frame window.

## Temporal

- **60 Hz.** `prepare_data.py` subsamples 120 Hz mocap with stride 2 and keeps 60 Hz as it is. All three AMASS subsets (CMU, BMLrub, HDM05) are 120 Hz. The test-time velocity error uses ×60.
- **Window:** 80 frames, which is 1.33 s.
- **Online use (ours):**
  - Sample the tracked poses at a fixed 60 Hz clock, interpolating from OpenXR's predicted poses, not render frames.
  - Keep a ring of 80 raw 54-dim frames, with velocities taken between consecutive 60 Hz samples.
  - Infer once per sample; the result is the pose of the newest sample.
  - This matches `ModelEgoPoser.test`, which slides the window one frame at a time.
  - Warm-up and gaps: pad by repeating the run's first frame with zero velocities (decided, [poser_server.md](poser_server.md#feature-builder-srcposerfeaturescpp)).
- `egoposer_30fps.pth`: `sample_stride: 2` takes every other frame of the 60 Hz feature rows, so it sees 40 frames at 30 Hz, but its velocity features are still 60 Hz differences. We don't use it.

## Hand visibility

`data/dataset_amass.py` `in_fov` takes the hand position in head-local coordinates (`inv(head 4×4)·p`, SMPL axes, z forward). A hand is in view when `acos(z/√(x²+z²)) ≤ fov_h/2` and `acos(z/√(y²+z²)) ≤ fov_v/2`. Masked features are set to 0, which reads as a hand "at the head's xy, on the floor, with a zero rotation".

## Code vs paper

- The paper has 59 features. The code has 60, and its feature 54–55 (the head's temporal delta) is always 0.
- The paper concatenates the slow and fast streams. The code **adds** them through one shared embedding.
- The paper's temporal normalisation is of world positions relative to frame 0. The code applies it after spatial normalisation, so the head's trajectory delta disappears.
- The paper's main method estimates shape (β ∈ ℝ¹⁶). The released configs have `shape_estimation: false`, so the body is the mean male.
- The paper doesn't give the frame rate or the transformer size. The code gives 60 Hz and 3 layers × 256 × 8 heads with a 2048-wide FFN.
- The `spatial_normalization` comment says to use false for outdoor scenes, yet the HPS/30 fps configs still set it true.

## Export

The forward pass is Linear, ReLU, MultiheadAttention, LayerNorm, add, slice and concat. There are no custom ops. The only part that won't trace cleanly is `input_masking` (boolean index assignment with a fresh `torch.zeros`), so export from the embedding onward and do steps 1–4 in the feature builder. ONNX export of that is straightforward. A hand-written C++ forward pass is also small: 1 embedding, 3 post-norm encoder layers and 2 MLP heads, about 4.1M fp32 weights.

## No-HMD synthesis

What has to be synthesised is all 54 raw features: head and both wrists, each with a rotation, its body-frame rotation increment, a position, and that position's frame difference.

- **Consistency.** The velocities must be the exact frame differences of the synthesised positions and rotations at 60 Hz. Generate a 60 Hz trajectory first, then differentiate it. Never set the velocities independently.
- **Head.** The horizontal position barely matters (it's removed per frame), but the head xy velocity is the only trajectory cue. Game locomotion speed fed in here means the model will "walk"; that's either desirable for no-HMD or a conflict with the gait layer (OPEN). The head height is absolute, so use the template's head-joint height, not the game's eye height. The rotation is the view yaw and pitch converted to the SMPL head frame. Pitch from look input will be far larger and faster than real head motion (a pitfall: clamp and smooth it).
- **Hands.** Use a weapon-attached or rest pose relative to the head. `egoposer_handtracking.pth` with the FoV flags false would mark the hands untracked, but the unmasked deltas 56–59 would still have to be plausible: give them the synthesised hand positions, or zeros (OOD). The flags of a hand that is always out of view never occurred in training (the FoV mask depends on the hand's pose, so the model is likely to infer "arms down").
- Swapping checkpoints between modes is cheap, since it's the same architecture.

## OPEN

- The `o_hand` offset and verification of the grip → wrist C matrices (`o_head` and the template heights are baked).
- Scaling player positions to the template: implemented uniformly, velocities included, from a conf eye height; a calibration step is open.
- Yaw robustness. The inputs aren't heading-normalised, and the training data isn't rotation-augmented (`dataset_amass.py`). STAGE yaw is arbitrary but AMASS headings vary, so this is probably fine. A heading canonicalisation wrapper is possible if not.
