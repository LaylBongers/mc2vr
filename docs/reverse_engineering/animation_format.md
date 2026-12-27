# Animation clip format (Havok 5.5 packfile)

The `data` chunk of an Animation file ([animation_binding.md](animation_binding.md#the-file)), decoder-level. Static + from the data, 2026-12-27 (all 4,232 skeletal clips of vz.wad + shell.wad, decoded with throwaway scripts). Plates: `hkaWaveletSkeletalAnimation_samplePartialTracks`, `WaveletAnim_*`, `Wavelet_Inverse`, `AnimQuant_*`, `AnimCompressed_RecomposeTracks`, `SkeletalAnim_TimeToFrame`, `hkaDeltaCompressedSkeletalAnimation_samplePartialTracks`, `DeltaAnim_*`; vtables `hka{Wavelet,DeltaCompressed,Interleaved}SkeletalAnimation_vtbl`.

## Census

- Every clip is one packfile, contents version `Havok-5.5.0-r1`, layout rules `04 01 00 01` (4-byte pointers, little endian, no padding reuse, empty-base optimisation), holding exactly two objects: an `hkaAnimationContainer` and one animation.
- Animation class: `hkaWaveletSkeletalAnimation` 4,103 (97 %), `hkaInterleavedSkeletalAnimation` 73, `hkaDeltaCompressedSkeletalAnimation` 56. No spline clips, no bindings, skeletons, annotation tracks, float tracks or extracted motion (root motion is `trnm`'s track instead). The `__classnames__` section lists ~30 exporter classes regardless; only the virtual fixups say what is present.
- Wavelet: blockSize 8 and preserved 0 in every clip; maxBitWidth 11 (3,538), 16 (307), 10 (129), 0 (129: no dynamic DOF). Delta: blockSize 8, preserved 1.
- 4,231 clips run at 30 fps (`(numberOfPoses − 1) / duration`), one at 15. `numberOfTransformTracks` equals `trnm`'s count in every clip; track i is bone hash i of `trnm`.
- The runtime class tables (hkClass objects built by static constructors, `0x00895ab0`, with nonzero sizes) match this 5.5 layout; the `Havok-3.0.0` … `Havok-5.5.0-r1` strings in the exe are the packfile versioning list.

## Packfile

- Header (0x40): `u32 0x57E0E057, u32 0x10C0C010, u32 userTag 0, u32 fileVersion 5, u8[4] layoutRules, i32 numSections (3), i32 contentsSectionIndex (2), i32 contentsSectionOffset (0), i32 contentsClassNameSectionIndex (0), i32 contentsClassNameSectionOffset (→ "hkaAnimationContainer"), char[16] contentsVersion, u32 flags, pad`.
- Section headers (0x30 each, from 0x40): `char[20] name` (NUL then 0xFF fill: `__classnames__`, `__types__`, `__data__`), then `u32 absoluteDataStart, localFixupsOffset, globalFixupsOffset, virtualFixupsOffset, exportsOffset, importsOffset, endOffset`, the last six relative to the section start.
- `__classnames__`: `{u32 signature, u8 0x09, name NUL}` entries, 0xFF fill; a class is named by the offset of its name string in this section. `__types__` is empty.
- `__data__`: object bytes in `[0, localFixupsOffset)`, pointer fields stored as 0. Local fixups `{i32 src, i32 dst}` (pointer at src → dst, same section), global fixups `{i32 src, i32 dstSection, i32 dst}`, virtual fixups `{i32 object, i32 classNameSection, i32 classNameOffset}` (one per object: its class). Each table is padded with −1 entries / 0xFF.
- Arrays are `{ptr, i32 count}` (hkClassMember type 26). The container is `{skeletons, animations, bindings, attachments, skins}` at `+0x00/+0x08/+0x10/+0x18/+0x20`; only `animations` is used (count 1 → one pointer → the animation object).

## Objects

`hkaSkeletalAnimation` base (0x24): `+0x00` vtable, `+0x04` u16 memSizeAndFlags, `+0x06` i16 refCount, `+0x08` u32 type (1 interleaved, 2 delta, 3 wavelet), `+0x0c` f32 duration, `+0x10` i32 numberOfTransformTracks, `+0x14` i32 numberOfFloatTracks, `+0x18` extractedMotion ptr, `+0x1c` annotationTracks array.

| class (size) | fields |
|---|---|
| Interleaved (0x34) | `+0x24` transforms array of `hkQsTransform` (48 bytes: T xyzw, Q xyzw, S xyzw), frame-major `[pose][track]`; `+0x2c` floats array |
| Wavelet (0x60) | `+0x24` numberOfPoses, `+0x28` blockSize, `+0x2c` qFormat, `+0x40` staticMaskIdx, `+0x44` staticDOFsIdx, `+0x48` blockIndexIdx, `+0x4c` blockIndexSize, `+0x50` quantizedDataIdx, `+0x54` quantizedDataSize, `+0x58` dataBuffer (u8 array) |
| Delta (0x68) | `+0x24` numberOfPoses, `+0x28` blockSize, `+0x2c` qFormat, `+0x40` quantizedDataIdx, `+0x44` quantizedDataSize, `+0x48` staticMaskIdx, `+0x4c` staticMaskSize, `+0x50` staticDOFsIdx, `+0x54` staticDOFsSize, `+0x58` totalBlockSize, `+0x5c` lastBlockSize, `+0x60` dataBuffer |

- qFormat (0x14): `u8 maxBitWidth, u8 preserved, pad, u32 numD` (dynamic DOF count), `u32 offsetIdx, scaleIdx, bitWidthIdx`. Every `*Idx` is a byte offset into dataBuffer: offsets `f32[numD]`, scales `f32[numD]`, bit widths `u8[numD]`, the static mask `u16[tracks + floatTracks]`, static DOFs `f32[]`, block index `u32[blockIndexSize]` (wavelet: byte offset of each block from quantizedDataIdx).

## Sampling

1. **Time → frame** (`SkeletalAnim_TimeToFrame`): f = (numberOfPoses − 1) · t / duration; frame = ⌊f⌋, clamped to numberOfPoses − 2 (delta then 1); delta = f − frame.
2. **Block** of frame: b = frame / blockSize; the sampler decodes block b, and block b+1 too when frame is a block's last (blocks don't overlap). Output `float[numD][blockSize]`.
3. **Lerp** each dynamic DOF between frame and frame+1.
4. **Recompose** (`AnimCompressed_RecomposeTracks`): per track the u16 mask m. `m & 3 == 2` → T = 0; `m & 0xc == 8` → Q = identity; `m & 0x30 == 0x20` → S = 1. Otherwise each component comes from the next dynamic value if its flag in `m >> 6` is set, else from the next static DOF, in the order T x (4) y (2) z (1), Q x (0x40) y (0x20) z (0x10) w (8), S x (0x200) y (0x100) z (0x80). A w of exactly ±2 is a marker: w = ±√(1 − min(1, x² + y² + z²)). Float tracks (none stock): mask 0 = dynamic. The quaternion isn't renormalised here (lerped components): normalise.

**Wavelet block** (`WaveletAnim_DecodeBlockDofs`): data = dataBuffer + quantizedDataIdx + blockIndex[b]; the numD DOF streams follow back to back. Per DOF i: bw = bitWidths[i], offset, scale; n = blockSize − preserved; zero = round(−offset · 2^bw / scale), minus 1 if it equals 2^bw.
- Stream (`WaveletAnim_UnpackSparse`): `preserved` raw f32s, a zero mask of ⌈n/8⌉ bytes (bit k, LSB first: coefficient k is `zero`), then the nonzero coefficients as bw-bit fields, LSB first, read from u16 little-endian words. The next DOF starts (32·preserved + n + bw·nonzero + 7) >> 3 bytes after this one.
- Dequantise (`AnimQuant_Dequantize`): c = (q + 0.5) · scale · 2^−bw + offset.
- Inverse transform (`Wavelet_Inverse`), blockSize 8: out[j] = Σₖ c[k] · M[k][j]:

| k | j 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|---|---|---|---|---|---|---|---|---|
| 0 | 1 | 1 | 1 | 1 | 1 | 1 | 1 | 1 |
| 1 | −0.5 | −0.25 | 0 | 0.25 | 0.5 | 0.5 | 0.5 | 0.5 |
| 2 | −0.5 | 0.0625 | 0.625 | 0.1875 | −0.25 | −0.25 | −0.25 | −0.25 |
| 3 | 0 | −0.0625 | −0.125 | −0.1875 | −0.25 | 0.25 | 0.75 | 0.75 |
| 4 | −0.5 | 0.625 | −0.25 | −0.125 | 0 | 0 | 0 | 0 |
| 5 | 0 | −0.125 | −0.25 | 0.75 | −0.25 | −0.125 | 0 | 0 |
| 6 | 0 | 0 | 0 | −0.125 | −0.25 | 0.75 | −0.25 | −0.25 |
| 7 | 0 | 0 | 0 | 0 | 0 | −0.125 | −0.25 | 0.75 |

  Longer blocks add lifting passes (−0.25 predict, 0.5 update, interleave) per doubling; no stock clip needs them.

**Delta block** (`DeltaAnim_DecodeBlockDofs`): n = min(blockSize, numberOfPoses − b · blockSize); data = dataBuffer + quantizedDataIdx + totalBlockSize · b. Per DOF a dense stream: `preserved` (1) raw f32, then n − preserved bw-bit fields (u16 words, LSB first), dequantised as above, then a running sum (`DeltaAnim_PrefixSum`); the next DOF starts ((n − preserved) · bw + 7)/8 + 4 · preserved bytes later.

## Verification (offline decode)

- 40 random wavelet clips at every frame: quaternions unit to 0.0015; the per-frame change across block boundaries has the same median as inside blocks (0.0065 vs 0.0063). Delta clips: unit to 0.01, no steps at block boundaries.
- Static tracks carry the skeleton's reference translations exactly (thigh (±0.086, −0.103, 0.028), shin 0.478, foot 0.383 in `pmc_hum_mattias`).
- The library's C++ decoder (`src/assets/animation`, [asset_library.md](../asset_library.md#animations)) reproduces the prototype's frames (wavelet, delta, interleaved) and decodes all 4,232 clips.
- The Sportbike rider's palm helpers land 1–2.4 cm from the handlebar grip hardpoints ([vehicle_seat_animations.md](vehicle_seat_animations.md#checks)); the car steer poses keep both palms on one 0.185–0.19 m circle.

## OPEN

- The lifting passes for blocks > 8 (unused by stock data).
- Who renormalises the lerped quaternions (presumably the pose blend).
