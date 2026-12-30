# Scene depth precision and reversed-Z

The scene depth is reversed-Z on a float depth buffer: near → 1, far → 0 with a finite far plane, compares GREATER(EQUAL), clears to 0. Implemented 2026-12-20, not yet seen live (open items at the end). Motivation: the first-person near plane of 5 cm ([first_person.md](first_person.md), "Own body in view") against the stock 0.2–0.3 m cost 4–6× depth resolution with the stock mapping, seen as z-fighting and shimmer on distant props.

## Precision

Stock D3D9 projection: `d = q·(1 − n/z)`, `q = f/(f − n)`. Its view-depth step is `Δz ≈ z²·ε/n`, ε = 2⁻²⁴ for both D24 and float depth in [0.5, 1): at n = 0.05 m, 1.2 cm at 100 m and 30 cm at 500 m.
- Reversed on float, `d ≈ n/z`: the step is relative, `Δz/z ≈ 2⁻²³` at any distance and nearly independent of n. One float step measures ≤ 2.3·10⁻⁷ of z over the whole range for n = 0.05–1, f = 200–3000 (stock, far half: up to 2.4·10⁻³).
- Reversed-Z on a 24-bit integer buffer gains nothing, so the format and the mapping change together.
- DepthBufferCopy (G32R32F, below) stores `z/w` as fp32; its linearising readers gain the same way.

## Float depth

- At the D3D9 level every scene depth is `D3DFMT_D24S8`: the carrier depth copies the engine's auto-depth desc (`render_outputs.cpp`, `create_surface`); the HUD layer (`hud.cpp`) and the shadow atlas (`shadow_surfaces.cpp`: D24S8 texture, else DF24, else a plain surface) are created the same way.
- **DXVK's mapping** (`d3d9_format.cpp`): D24S8 → `VK_FORMAT_D24_UNORM_S8_UINT` only if that format supports depth attachment plus sampling and `d3d9.useD32forD24` is off; otherwise `VK_FORMAT_D32_SFLOAT_S8_UINT` (D24X8, DF24 → `D32_SFLOAT`). RADV (RX 7800 XT) has no usable D24, so there it was already float; NVIDIA and Intel have native D24.
- **The launcher sets `DXVK_CONFIG=d3d9.useD32forD24 = True`** for the game ([launcher.md](launcher.md#dxvk-configuration)), so every D24S8/D24X8/DF24/INTZ surface is float on every GPU.
- **Start-up invariant** (`reversed_z::on_scene_depth_created`, from `render_outputs`' depth creation): the carrier depth's `ID3D9VkInteropTexture::GetVulkanImageInfo` format must be `VK_FORMAT_D32_SFLOAT_S8_UINT` (130), else fatal. DXVK's `D3D9Surface::QueryInterface` answers that interface for a plain surface with its image's interop object (DXVK master, `d3d9_surface.cpp`). Log: `depth: scene depth <ptr> WxH: D3D format 75 -> VkFormat 130 (VK_FORMAT_D32_SFLOAT_S8_UINT), N samples, reversed-Z`.

### DXVK float-depth options (d3d9_format.cpp, d3d9_adapter.cpp)

| D3D9 format | DXVK Vulkan format | Stencil | MSAA | Usable here |
|---|---|---|---|---|
| D24S8 | D24_UNORM_S8, else / with `useD32forD24` **D32_SFLOAT_S8** | yes | yes | **yes** |
| D32F_LOCKABLE | D32_SFLOAT (not on Intel) | no | **rejected** (`CheckDeviceMultiSampleType` refuses D16/D32/D32F lockable and INTZ) | no: `msaa=4` and the scene stencil |
| D24FS8 | D24_UNORM_S8, Intel only (empty mapping elsewhere) | yes | — | no: not float, not exposed |
| INTZ | D24_UNORM_S8 (fallback D32_SFLOAT_S8), raw-depth sampling | yes | rejected | not needed |
| DF24 / DF16 | D24_UNORM / D16 (fallback D32_SFLOAT), raw sampling; not on NVIDIA | no | — | not needed |
| RAWZ, D32 | unsupported | | | |

- Nothing in the scene samples a depth buffer ([msaa.md](msaa.md): post effects read DepthBufferCopy), so the hardware depth needs neither sampling nor a resolve.
- **The stencil is used:** the minimap's mask needs it (op-15 stencil clear). `SubmitToGPU`'s `stencilMode` 1 has no reader and no stock writer ([reverse_engineering/water_stencil.md](reverse_engineering/water_stencil.md)). A stencil-less format is out.
- **Depth bias** (DXVK `BindDepthBias`): `D3DRS_DEPTHBIAS` × `m_depthBiasScale`; the slope term unscaled. On a float attachment Vulkan's constant unit is 2^(e−23) of the primitive's maximum exponent, so it shrinks with the depth value as reversed-Z precision does.
- **Viewport** (DXVK master): `SetViewport` stores a window with MinZ ≥ MaxZ as `[MinZ, MinZ + 0.001]`, and the bind widens MaxZ to at least MinZ + 0.001 when MinZ < 0.5. Every reversed window value is below 0.5 (the sky window, [clouds.md](clouds.md#reversed-z)).

## Projection

- **`ViewContext_BuildCameraConstants`** (reimplementation): `p[10] = −n/(f − n)`, `p[14] = n·q` (`reversed_z::reversed_projection_row`, `vr/reversed_z_math.hpp`; the stock `|p[14]|` bit for bit), before the VP multiply, so `ctx->viewProj`, every `g_ViewContextTable` record and the HMD view stamp follow.
- **View set: every view built there** (main, the second HMD view, shell view slot 0, the water reflection view). Why not exempt the reflection view: its `ZBuf` is created by VM code, so its pointer isn't ours to classify; reversing it costs nothing and its compares follow the device-level flip; and the builder keeps one rule with no per-view branch. Reflections are off in the live settings.
- **Readers of `ctx->proj[10]/[14]` follow** (byte scan of `.text` for `+0xb48`/`+0xb58`): the sky window and `PgSkyFP.projectParams` (`sky_emit.cpp`), the composite `projectParams` (`bloom_emit_passes.cpp`), water surface `FUN_00487610`, water depth pass `FUN_00487ea0`, `FUN_0046d6c0`, undefined code at `0x00493c64`.
- **The shadow boxes' `ProjectParams.zw`** (PS c3, from VM code): checked and, if stock-sense, mirrored in `view_rewrite::on_record_ps_constant` ([view_rewrite.md](view_rewrite.md)); the log line says which case applies.
- `World_ProjectToNdc` (VM) uses the view's VP: world-marker depths follow.
- **Per-eye rewrite** (`vp_camera`): generic in A/B. `decompose`'s depth-row check tolerance is `1e-3·(|A| + 1)`; `clip_delta` divides by B (n·q ≠ 0). Recovering B from the VP is better conditioned than with the stock row (A·(F·C) is ~2.5·10⁻⁵ · |C| instead of ~|C|).
- **Clouds:** the sky matrices' own depth terms are mirrored, `(1 − A', −B')`; the dome and sun sit in DXVK's widened window ([clouds.md](clouds.md#reversed-z)).
- **Vertex shaders that read their clip z for more than the depth** see the reversed value; for any mirrored row z' = w − z exactly, so the stock-sense depth is w − z'. A scan of every `shader3.bin` VS for clip z reaching anything but `o0` found two families: `PgCloudRenderVP2` (screen uv = xy / z; reimplemented, the sky quadrants: [clouds.md](clouds.md#reversed-z)) and the water surface VSs (reimplemented, below). `PgBlobShadowVP` passes clip zw on, but its PS reads them only through `texldp` on a 2D sampler (xy / w).
- **Shadow cascades stay standard:** their light matrices come from `ViewContext_FitShadowCascades`, into the atlas.
- D3D9 clip space is `0 ≤ z ≤ w`; reversed, the near plane is `z = w` and the far plane `z = 0`; clipping is unchanged. No fixed-function projection (`SetTransform` is never called).

## Surfaces

A reversed surface holds reversed depths and is cleared to 0. Every depth surface is reversed except two whose depth producers don't use the view projection (`reversed_z::is_reversed_surface`, by the live pointers):

| Surface | Reversed |
|---|---|
| Carrier depth = scene depth `+0x3ea0` (alias) = auto depth `+0x3e94` = `g_Dx9AutoDepthRef`; the engine's own scene depth with in-game AA, mapped onto it by scene MSAA | yes |
| Half-res depth `+0x3ea8`, filled by `Pg2DDepthFP` from DepthBufferCopy | yes |
| Water reflection `ZBuf` (VM-created) | yes, with the reflection view |
| Any other (the device's implicit depth after CreateDevice/Reset; unknown ones show in the census) | yes |
| **Shadow atlas** (`RenderShell::shadowSurface`): orthographic light matrices, own Clear (Z = 1) and bias | **no** |
| **HUD layer depth** (`hud::depth_surface`): 2D, own Clear | **no** |

DepthBufferCopy and its stand-ins are G32R32F colour targets holding `z/w` from the PS `depthXform` (the per-eye view record, so reversed). Its clear on entering view type 1 is `0xff00ff00` (R = 0 = far, G = 1 = the blur mask) in the `RenderShell_SetViewType` reimplementation ([reimpl.md](reimpl.md)); the original cleared `0xffffffff` (`0x008568f7`).

## Depth state at the device

`vr/reversed_z.cpp` (policy), `hooks/depth_state.cpp` (device vtable SetRenderState 57, Clear 43 and SetVertexShader 92, installed at the device's birth before the debug censuses' slots). The game's `Dx9_*` caches hold the logical (stock-sense) values; the device gets the physical ones ([hooks.md](hooks.md), the device-vtable rule's second exception).

**The model:** the compare and bias are a property of the bound surface; depths that don't come from the view's projection are a property of the vertex shader.
- **Every draw into a reversed surface** gets the reversed compare and bias; standard surfaces (and no surface) are stock. Binding no surface keeps the current surface class.
- **Projected depths** come from the view's reversed projection: every vertex shader in `shader3.bin` that takes the view's camera (`viewContextData`, 140 shaders), an explicit camera matrix built from the view (`LocalToProj`: the projected shadow boxes) or the clouds' `g_ViewProjMtx`.
- **Screen-space depths** are literals in the stock sense (0 = nearest, 1 = far), written by the other 9 vertex shaders in `shader3.bin`. They are reimplemented ([shaders.md](shaders.md)): each writes `z' = z + flag · (w − 2z)` (`reimpl/shaders/screen_depth.hlsli`), so a literal NDC depth z lands at 1 − z while the flag is 1. Under the reversed compare against the reversed buffer, that passes exactly where z passed the stock compare against the stock buffer, for every compare and literal: z = 0 always passes, z = 1 only on empty pixels.
  - Their literals: `Pg2DVP`, `PgAtmosphereVP`, `Pg2DDepthFilterVP` and `PgRainVP` write z = 0; `Pg2DDepthVP` the vertex's z (the HUD's `Hud_DrawQuad` markers go through it, presumably); the Scaleform shaders the vertex's z and w; the water wake shaders their own `WakeWorldUV` projection (into the wake maps).
  - **The flag** is VS float constant c255 (`mc2vrReversedDepth.x`, `reversed_z::kReversedDepthRegister`): none of the 9 originals declares it, and none of them uses a constant above c4. `reversed_z` holds it at 1 while the bound depth surface is reversed and 0 otherwise, at every draw of one of these shaders: it is uploaded (through the device's own SetVertexShaderConstantF) when one of them is bound, when the surface class changes while one is bound, after any SetVertexShaderConstantF covering c255, and after Reset and a state block's Apply (the bound shader is read back).
  - **Depth bias** on a reversed surface is negated for these draws too: with z → 1 − z the stock bias towards the viewer is the negated one, as for projected depths.
  - **The HUD's world markers:** `Hud_DrawQuad` takes its depth from `World_ProjectToNdc`, which carries the view's reversed projection. Our reimplemented `Hud_DrawQuad` (`reimpl/hud/draw_quad.cpp`) converts a nonzero depth back to the stock sense (1 − d) for the screen-space convention; pinned markers' 0 is already a stock literal.

History (2026-12-20):
- **First live run, the mapping keyed on the surface alone** (no screen-space convention): the world never appeared; the loading screen's HUD stayed and smeared. The records never set `ZENABLE`/`ZFUNC` themselves (`SubmitToGPU` sets only `ZWRITEENABLE` and the stencil), so every draw depth-tested with the default LESSEQUAL, physically GREATEREQUAL; the composite's screen quad (z = 0) failed wherever geometry had been drawn, so the front kept its old contents. Format line fine, `misses=0`, `compares remapped` 0–3 per window, `hud: composites=0`.
- **Second live run, the mapping per record** (reversed only for projected draws into a reversed surface, screen-space draws stock on any surface): the world draws. The sky splits into four screen quadrants of different brightness and the sun is cut at the quadrant edges. The census: about 4 draws per frame in view type 5, screen-space on the reversed scene depth with ZENABLE on (3850 per 900 frames); their shaders weren't named (the deployed carrier predated the shader-pair census). A stock compare only preserves literal z = 0 against a reversed buffer; a literal meaning "far" fails.
- **An inverted viewport depth range** (MinZ = 1 − MinZ, MaxZ = 1 − MaxZ for screen-space draws) is not available through DXVK: `D3D9DeviceEx::SetViewport` stores `MaxZ = MinZ < MaxZ ? MaxZ : MinZ + 0.001` (any MinZ ≥ MaxZ becomes a 0.001-wide window at MinZ), and the bind uses `clamp(max(MaxZ, MinZ + zBias))`. Vulkan allows minDepth > maxDepth, but the D3D9 path never passes one. Hence the vertex-shader convention.

The translations:
- **SetRenderState**, while the bound surface is reversed: `ZFUNC` LESS↔GREATER, LESSEQUAL↔GREATEREQUAL (NEVER/EQUAL/NOTEQUAL/ALWAYS unchanged); `DEPTHBIAS` and `SLOPESCALEDEPTHBIAS` negated by the sign bit. All involutions (tested offline).
- **Clear** with `D3DCLEAR_ZBUFFER` while a reversed surface is bound: Z → 1 − Z. This covers `LtiRenderer_BeginSubmit`'s TARGET|Z|STENCIL clear (Z = 1), render-command op 15, the precache stream and anything else, since all reach the device's Clear.
- **Logical state** (ZFUNC, DEPTHBIAS, SLOPESCALEDEPTHBIAS; ZENABLE for the counters) is tracked in the hook from every call. The physical state is re-issued from it through the device's own SetRenderState:
  - when the bound surface switches between reversed and standard (`SetDepthStencilSurface` slot 39, and scene MSAA's depth-follows-RT0 rebind);
  - after CreateDevice and a successful Reset (D3D9 defaults; the bound surface and vertex shader are queried);
  - after a state block's Apply (the HUD composite, the linear pipeline's present encode: `reversed_z::reassert`), since DXVK applies blocks past the vtable.
- **Misses:** a record draw depth-testing a reversed surface whose vertex shader is neither one of ours nor takes the view's camera (an original screen-space shader, e.g. from another container, or none: unflipped literals), logged with its bytecode hash; a Clear leaving Z = 1 on a reversed surface; the device's own ZFUNC (`GetRenderState`) differing from the translation of the logical one, checked at each reversed Clear and after a re-assert. Expected 0; the first 8 of a run are logged (`depth: MISS #k: …`).

## Depth readers

All linearise DepthBufferCopy's `.x` (or a copy) as `y/(d − x)` with (A, B) from `ctx->proj`, exact for any `d = A + B/z`. A clear value of 0 gives `z = f` (finite far), as 1 did.

| Reader | Shader | Reversed |
|---|---|---|
| Sky haze | `PgSkyFP` (ours in modern, original in classic) | follows `projectParams` |
| Water surface | `PgWaterFP*`, `PgWaterFPDWE` (ours), comparisons between linearised depths | follows |
| Composite DOF | `PgToneMappingFP` (DOF off) | follows |
| Projected shadow boxes | `0x68d0` (stock), `w/(d − z)` with `ProjectParams.zw` | `.zw` checked/mirrored (above) |
| Heat shimmer | `PgShimmerFP` (`0x211720`, stock) | follows `projectParams.xy` |
| Water depth pass | `PgZPassWaterFP` | **reimplemented**: keeps own ≥ stored ([shaders.md](shaders.md)) |
| Half-res depth fill | `Pg2DDepthFP` | **reimplemented**: the farthest of 4 taps is the min |
| Unknown blur PS | `0x1fdad0` (stock): masks on `depthMap.z < 1/255` | `.z` of a two-channel texture reads 1; use unknown |
| Debug | `PgLtiDebugZPassFP` (`0x1e0ed0`) | debug only |
| Particles (half-res) | hardware compare against `+0x3ea8` | via the ZFUNC flip |

Writers into DepthBufferCopy (`0x211020`, `0x2112f0`, `0x2114b0`) take `z/w` from `depthXform` and need no change.

## Other depth interpreters

- **Occlusion queries** ([occluder_boxes.md](occluder_boxes.md)): the boxes test against the prepass depth with the default compare, flipped at the device.
- **HUD and markers** ([hud.md](hud.md)): drawn by the screen-space vertex shaders; world markers' `World_ProjectToNdc` depth is converted to the stock sense at `Hud_DrawQuad` (above). Headset frames draw the HUD records into the HUD layer's own (standard) depth, flag 0.
- **CPU readbacks:** none of depth. The culling frustum, camera clearance and shadow fit use the near value, not the depth buffer.
- **Eye images, replay, mirror:** colour only. Motion-blur reprojection is removed ([motion_blur.md](motion_blur.md)).

## Logs

- **Format line** at the first takeover (above).
- **Always-on**, every 10 s: `depth: window: compares remapped=… biases flipped=… clears flipped=… reissues=… flagUploads=… misses=… | binds reversed=… standard=… none=…`; `misses`: the misses above. And `depth: draws depth-testing a reversed surface by view type (camera/screen/missed): vtN=a/b/c …`: record draws with ZENABLE on a reversed surface, by the vertex shader's depth (the view's camera, one of ours, or a miss).
- **Shaders:** `shaders: <hash> <name> -> reimplementation` at each vertex shader's first substitution, and `shaders: window: CreateVertexShader calls=… | substituted: …`.
- **`debug_depth_census=on`**, every 10 s: `depth census: window: renderStates=… clears=… entries=… surfaces=…`; per view type `depth census: draws view type N: VS depth camera|screen-space, depth reversed|standard|none, ZENABLE on|off xN`; per surface `depth census: surface <ptr> reversed|standard: D3D format F WxH ms=M -> VkFormat V`; per distinct value and caller `depth census: ZFUNC LESSEQUAL -> GREATEREQUAL on <ptr> (reversed) xN | caller=<ret> <- <caller above>`, the same for `DEPTHBIAS`/`SLOPESCALEDEPTHBIAS` (bits and value) and `Clear flags=TZS colour=0x… z 1 -> 0`.
- **Census shader pairs:** `depth census: screen-space draws on a reversed surface, view type N: VS <hash> (<name>|original) PS <hash> (<name>|original) xN`, the FNV-1a hashes of the created bytecode (ours for ours; originals' names from `tools/shader_hash.py`).
- **Shadow boxes:** `view: shadow boxes: ProjectParams.zw (reversed-Z) reversed=… mirrored=… other=…`.
- **Offline:** `tools/shader_equiv.py` (the reversed pixel-shader originals; the vertex shaders with the flag off, and with it on z = w − z) and `tools/shader_iface.py`.

## Cost

None from the format on RADV (already 32-bit float + stencil). Elsewhere D32S8 against D24S8 is ~5 against 4 bytes per sample. The device-level translation adds a switch per SetRenderState, Clear and SetVertexShader; the screen-space vertex shaders one `mad`.

## OPEN (live)

- The format line: `VkFormat 130`, on RADV and on a native-D24 GPU (where it depends on `DXVK_CONFIG` taking effect).
- Census over a gameplay run: every ZFUNC/bias/Clear source (op 1, Scaleform, VM code, the prepass's nonzero bias) and every depth surface with its kind; no unexpected surface classified reversed (a 2D or orthographic pass with its own depth would need adding to the standard set); `misses=0`.
- The shadow boxes' `ProjectParams.zw` case.
- The half-res depth's format (the census shows it); half-res particles still occluded correctly.
- **Sky quadrants: cause found, fix not yet seen live.** The four screen quadrants (sun cut at their edges) were the cloud layer: `PgCloudRenderVP2`'s screen uv divides by clip z, which became ≈ 1 under the mirrored sky depth terms ([clouds.md](clouds.md#reversed-z)). The composite pair named by the census (`PgAtmosphereVP` + `PgToneMappingFP`) was a bystander. Expected: a continuous cloud layer, the sun whole; the `shaders: 4fc8739f PgCloudRenderVP2 -> reimplementation` line; render 2's draws under `camera` in the draws line.
- **Water surface refraction: reimplemented, not yet seen live.** `PgWaterVP{0,2,3,5}_NVT` / `PgWaterVPnvt_*` (`b721ebce`, `54f67400`, `676e5760`) wrote `TEXCOORD3.z = w²·0.1 / z`, the scale of `PgWaterFP*`'s refraction offset; reversed, that grew by ~w/n (~200× at 10 m). Ours divide by w − z ([shaders.md](shaders.md)); `COLOR0.w = z/w` stays reversed (the PS linearises it). Expected: refraction distortion as in the stock game, near and far.
- **`flagUploads=0`** in every window of that run, while the screen-space shaders draw correctly against the reversed depth: either the counter misses the path that sets VS c255, or the flag reaches the shaders another way. Unexplained.
- The draws line's `missed` column was 0 (the screen-space list complete for `shader3.bin`; `shader3Low.bin` and other containers, if used, unchecked).
- Sky dome, sun and clouds in DXVK's widened window ([clouds.md](clouds.md#reversed-z)); the water's depth pass and surface; world markers depth-tested, pinned markers and the HUD on top.
- Draws with view slot 0 against the scene depth; the `0x1fdad0` blur PS.
- CPU-side checks on `World_ProjectToNdc`'s z (a "behind the camera" test of the form z > 1 would now see z < 0 instead): not read.
- The distant z-fighting and prop shimmer at n = 5 cm, which this is for.
