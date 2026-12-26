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
- Wrists (SMPL joints 20 and 21): `R_A = W · R_X_grip · C` and `p_wrist = p_grip + R_A·O`, per hand; see Grip → wrist below.
- **Head position offset.** The model's "head" is SMPL joint 15 (roughly mid-head or skull base, not the eyes): `p_head15 = p_eyes + R_A_head·o_head`, `o_head` baked from the SMPL-H male template (J15 minus the midpoint of eye vertices 2800/6260): (−0.002, −0.091, −0.065) in the head frame.

### Grip → wrist (ours, derived 2026-12-20)

**The grip pose** (OpenXR 1.1 specification, "Standard pose identifiers", <https://registry.khronos.org/OpenXR/specs/1.1/html/xrspec.html#semantic-paths-standard-pose-identifiers>, quoted):

> The grip position: For tracked hands: The user's palm centroid when closing the fist, at the surface of the palm. For handheld motion controllers: A fixed position within the controller that generally lines up with the palm centroid when held by a hand in a neutral position. This position should be adjusted left or right to center the position within the controller's grip.
> The grip orientation's +X axis: When you completely open your hand to form a flat 5-finger pose, the ray that is normal to the user's palm (away from the palm in the left hand, into the palm in the right hand).
> The grip orientation's -Z axis: When you close your hand partially (as if holding the controller), the ray that goes through the center of the tube formed by your non-thumb fingers, in the direction of little finger to thumb.
> The grip orientation's +Y axis: orthogonal to +Z and +X using the right-hand rule.

So the grip is a frame on the hand, not on the controller. With a natural hold both hands' +X point to the user's right, and +Y points from the knuckles toward the wrist.

**The SMPL wrist frame.** At the template's rest (T-pose, palms down) joints 20/21 have the canonical axes (+x body left, +y up, +z forward). Left fingers point +x, right fingers −x, thumbs +z.

**Derivation** (`tools/egoposer_export.py` `bake_grip`, from the template's mesh and its 52-joint regressor, betas 0), per hand:

- Palm normal: normal to the plane of the wrist → middle-finger base (joints 25/40) line and the knuckle line (pinky base 28/43 → index base 22/37), on the side facing down. Grip +X is that normal for the left hand and its negative for the right.
- Tube axis: the fingers flex about their base joints, which lie along the knuckle line, so the tube the closed fingers form runs along it. Grip −Z is pinky base → index base, made orthogonal to +X. It is 13.5–13.9° off the perpendicular to the finger direction: the knuckle line is oblique, so the handle crosses the palm at about 104° to the fingers (power-grip literature puts a held handle at about 100–110° to the forearm).
- Grip origin: the palm centroid at the palm's surface, the area centroid of the faces skinned to the wrist joint (the palm without the fingers, 60–63 cm²) whose normals face the palm side.
- `C` has the grip's X, Y, Z (in the wrist frame) as its rows, so that `R_wrist = R_grip · C`. `O` is the wrist joint minus the palm centroid, in the wrist frame (template metres; the feature builder adds it after scaling, like `o_head`).

| hand | C (rows) | O (m) |
|---|---|---|
| left | (−0.068, −0.995, 0.075) / (−0.963, 0.085, 0.257) / (−0.262, −0.055, −0.964) | (−0.057, 0.025, 0.005) |
| right | (−0.044, 0.996, −0.078) / (0.972, 0.061, 0.225) / (0.229, −0.066, −0.971) | (0.056, 0.023, 0.002) |

`C` and `O` are baked into `rest_joints.bin` (v2) with the joints. The server's feature builder and its Python twin read them there, and the carrier takes them from the server's `RestSkeleton` ([poser_server.md](poser_server.md#shared-memory-srccommonposer_shmhpp)), so there is one source.

The first guess it replaced (until 2026-12-20) took the axis definitions alone: the tube exactly perpendicular to the fingers (C_L rows (0,−1,0)/(−1,0,0)/(0,0,−1), C_R (0,1,0)/(1,0,0)/(0,0,−1)), and O = 8 cm straight back along the forearm, with no palm-to-wrist depth.

**Consistency.** Grips derived by inverting this mapping from known template postures reproduce EgoPoser's exact-wrist-input result, so the mapping is self-consistent; whether real runtimes place the grip where the specification says shows live in the server's `wrists vs fed` line (2026-12-20: 3.5–5.8 cm average, EgoPoser's own error on exact inputs being 2–6 cm).

- The derived mapping reproduces the exact-input baseline (EgoPoser fed the wrist joints themselves) to 0.00 mm. The conversion chain adds no error.
- EgoPoser's own wrist error on those exact inputs is 1.9–6.4 cm, and 8.4–9.4 cm on the right wrist with arms forward while looking down. It is over 5 cm in the forward, raised and look-down postures, for one wrist or both.
- The same controllers through the first guess (eye height 1.683 m), wrist error L / R in cm, derived → first guess:

| posture | derived | first guess |
|---|---|---|
| hanging | 2.6 / 2.1 | 4.9 / 4.8 |
| forward | 3.7 / 6.0 | 3.2 / 12.2 |
| raised | 5.1 / 6.4 | 7.5 / 9.7 |
| to the sides | 3.8 / 3.9 | 7.5 / 7.6 |
| forward, looking down | 5.1 / 9.4 | 9.0 / 16.2 |

- This checks the pipeline from end to end, given the derivation: the "true" controllers are the spec's definition applied to the template hand. It cannot check how a runtime places the grip on a physical controller.
- Natural holds have the grip −Z pointing forward with the arms hanging (+6°), and up (+75°) with the arms straight forward and the wrist neutral. Grips pointing down with the arms hanging, or level with the arms forward, mean a wrist bent 75–80°, and the network moves those wrists by 15–20 cm under either mapping.
- Live, the poser server logs EgoPoser's wrists against the fed ones every 10 s ([poser_server.md](poser_server.md#logs)).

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

## Temporal smoothing and IK: the authors' guidance

What EgoPoser's paper and repo, and AvatarPoser (its predecessor), say about post-processing the network's output. Read 2026-12-20: the paper at <https://arxiv.org/html/2308.06493> (v3), the repo at commit `bc8ecc3`, AvatarPoser at <https://arxiv.org/html/2207.13784> (v1).

- **The paper has no filter and no IK.** §4.6 (Limitations): "Third, our method has no post-processing steps." and "This could however further improve estimation accuracy or enhance physical plausibility." Its smoothness metric is MPJVE (§4.2: "Mean Per Joint Velocity Error (MPJVE [cm/s]) as our main evaluation metrics to determine estimation accuracy and smoothness"); there is no jitter metric in the paper.
- **The paper points to IK in related work** (§2): AvatarPoser "combining a Transformer-based neural network with inverse kinematics (IK) optimization for realistic predictions that match the observations", and MANIKIN, "a biomechanically accurate, differentiable full-body IK framework that matches observations and reduces ground penetration" (Jiang et al., ECCV 2024).
- **The repo has a one-euro filter, for one config.** `model_egoposer.py` `one_euro_filter(x, fps, min_cutoff=1.0, beta=0.0, d_cutoff=1.0)`: "causal One Euro filter (Casiez et al., CHI 2012)", applied in `test()` to the predicted 6D rotations (global orientation and the 21 local ones, each component on its own, the cutoff from that component's speed), then re-orthonormalised ("the filtered 6D is orthonormalized again (Gram-Schmidt)", `utils_transform.bgs`). Only `options/test_egoposer_nymeria_wilor.yaml` enables it: `fps: 30`, `smoothing: min_cutoff: 2.0, beta: 0.5`, commented "causal One Euro filter of the predicted rotations against jitter from the intermittent hand input (chosen on the val split)". The AMASS configs, `test_egoposer.yaml` (our `egoposer.pth`) among them, have no smoothing. `test_headonly.py` reports a jitter metric, `'Jitter [m/s^3]'`: the mean norm of the third difference of joint positions × fps³.
- **AvatarPoser's IK** (§3.3, "Inverse-Kinematics Module"): "our IK Module adjusts the estimated rotation angles of joints on the shoulder and elbow to reduce the error of hand positions", "We thereby fix the position of the shoulder and do not optimize the other rotation angles"; the loss is the squared hand-position error; "we leverage the Adam optimizer … We set the learning rate as 1×10⁻³"; §4.4: "Each iteration costs approximately 6 ms, so we set the number of iterations to 5" and "the speed could be accelerated by adopting a more standard non-linear optimization". Without it the hand error rises "by almost 41%" while the full-body MPJPE barely changes (8.05 vs 8.07 cm, Table 3). On generic end-effector IK (§4.2): "Final IK gives the worst result on MPJPE and MPJRE because it optimizes the pose of the end-effectors without considering the smoothness of other body joints." AvatarPoser has no output filter; on jitter (§1): "Even with a tracked pelvis joint, animations from estimated lower-body joints sometimes contain jitter and sliding artifacts."

How the mod follows it (ours):

- **IK:** the same idea, solved exactly: the arms' two-bone IK moves the shoulder and elbow chain so the hand lands on the grip, as AvatarPoser's module does, but analytically instead of 5 Adam steps; the spine and legs are solved too, against the HMD and the planted feet ([full_body.md](body_placement.md)).
- **Filter:** the repo's form (one-euro on the 6D output, then Gram-Schmidt), run by the poser server per inference, with the parameters derived for our input rather than the Nymeria config's (30 fps, video hand tracking): [poser_server.md](poser_server.md#temporal-filter-srcposerfiltercpp).
- **Where EgoPoser's jitter comes from (ours, measured 2026-12-20, `tools/egoposer_filter_fit.py` and experiments).** Fed smooth synthetic tracking, EgoPoser's output is smooth (the pelvis turns 0.010°/inference on a standing stream with sway). White noise on its inputs comes out amplified, roughly in proportion: 0.3 mm / 0.05° per axis gives 0.075°/inference on the pelvis, 1 mm / 0.2° gives 0.24°. Its velocity features difference the noise, and the training mocap (AMASS) had none. At the published Lighthouse noise (sample-to-sample RMS "below 0.02 cm and 0.02° in all cases", Niehorster, Li & Lappe 2017, i-Perception 8(3), HTC Vive HMD at 90 Hz) the noise jitter is 0.039°/inference averaged over the joints.

## OPEN

- Grip → wrist on real controllers: whether the runtime's grip pose matches the spec's hand-based definition (the live wrist-vs-fed line shows it). `o_head`, the template heights and `C`/`O` are baked.
- Scaling player positions to the template: implemented uniformly, velocities included, from a conf eye height; a calibration step is open.
- Yaw robustness. The inputs aren't heading-normalised, and the training data isn't rotation-augmented (`dataset_amass.py`). STAGE yaw is arbitrary but AMASS headings vary, so this is probably fine. A heading canonicalisation wrapper is possible if not.
- Pelvis looking down: on exact inputs EgoPoser puts it 5–9 cm behind the true one (arms hanging or forward, 40–75° of neck and upper-spine flexion), within 0.5 cm standing level ([body_placement.md](body_placement.md#pelvis-behind-the-head-looking-down)).
- Absolute foot height: even on exact inputs EgoPoser's feet stand 3–9 cm above its floor (most when looking down); the carrier's legs are procedural and don't use its feet ([full_body.md](body_feet.md)).
