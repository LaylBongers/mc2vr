# Code structure

How the source is organized, and the reasoning behind the split. It describes the current layout. It isn't a checklist: where something doesn't fit cleanly, the reasoning matters more than the boxes.

## Top level

- **`src/launcher/`**: prepares the VR environment, starts the game suspended, injects the carrier ([launcher.md](launcher.md)).
- **`src/game/`** (`mc2vr_game` library): facts about `Mercenaries2.exe`, without mod behavior, mirroring the Ghidra project and keyed to the exe hash.
  - Typed data: structs with offset `static_assert`s, and `Global<T, VA>` globals under their Ghidra names.
  - Original functions as typed callables (`function.hpp`): parameter locations and callee pops. The call shim that makes them callable lives here too.
  - `addresses.h` holds hook/probe sites and older offset macros; the typed headers are the newer form.
- **`src/carrier/`**: the injected DLL; layout below.
- **`src/poser/`** (64-bit, build/win64): the poser server, EgoPoser on the CPU ([poser_server.md](poser_server.md)). `mc2vr_poser_core` (files, feature builder, forward pass, FK; no Windows process code) plus `main.cpp` (the process, the shared memory, the log).
- **`src/assets/`** (`mc2vr_assets` library): the asset toolset's core — the engine's wad / UCFX / Model / TDB formats, the asset files and their inheritance, the package build ([asset_library.md](asset_library.md)). A `src/` library, not a tool, because programs link it: the packager and the GTK4 editor. Native Linux and win64 only. GTK-free, depends only on `vendor/zlib-1.4` and `vendor/tomlplusplus`; its own CMake project when configured standalone (`build/host`); the win32 configure builds its packager natively for the wad ([build.md](build.md#asset-packager)).
- **`src/editor/`** (`mc2vr_editor`): the GTK4 asset editor over `src/assets/` ([editor.md](editor.md)): `model/` the GTK-free app model (tested), `render/` the GL viewport (libepoxy), `app/` the GTK front end. Native Linux and win64; GTK4 / libepoxy are optional system dependencies (skipped without them), built by `src/assets`' standalone project only, never by the wad build. `./launch_editor.sh` builds and starts it.
- **`src/packager/`** (`mc2vr_packager`): the packager CLI over `src/assets/` (native Linux, win64). In `src/` because it ships: the launcher will run it to build the client-side patches from the user's game data ([asset_library.md](asset_library.md#client-side-packaging)). Built by `src/assets/`' standalone project; runs the `mc2vr_wad` build.
- **`src/common/`**: the communication between the mod's processes, compiled by every side that talks (i686 and x86-64): the carrier ↔ poser server shared-memory protocol (`poser_shm.hpp`: fixed-width POD, layout `static_assert`ed) and the poser server's named objects the launcher, the carrier and the server open (`poser_names.h`, C). Only what crosses a process boundary at run time belongs here. No dependencies.
- **No code is shared between the carrier and the asset toolchain**: they meet only in the packaged data, as the engine meets its content tools. The mod's template components are defined as assets (`assets/components/*.toml`, the `component` kind, [mod_assets.md](mod_assets.md#vr-components)): the toolchain writes the `world`'s `schm` from them; the carrier carries its own readers (row structs, field names, defaults: `hooks/vr_components`), reads by field name and logs drift from the data's `schm`. A convention both sides follow (the seat hips hardpoint's name) is implemented once on each side, each pointing at the other.
- **`tools/`**: offline tools (`securom_trace.py`, `analyze_dumps.py`, `egoposer_export.py`; the asset pipeline's Blender step `blender_export_gltf.py`, [mod_assets.md](mod_assets.md); RE readers `wad_extract.py`, `tdb_dump.py`, `lua_dis.py`) and the tests in `tools/test/` ([build.md](build.md#dependencies--tools)).
- **`assets/`**: the mod's source assets (one TOML file per asset in `models/`, `scripts/`, beside its sources: `*.blend`, `*.lua` = our versions of the game's Lua modules; `package.toml`), built into `build/data/mc2vr.wad` ([mod_assets.md](mod_assets.md), [mod_scripts.md](mod_scripts.md)).
- **`data/`** (git-ignored): third-party inputs only (the licensed EgoPoser / SMPL-H files, exported symbols). Everything generated goes under `build/` (`build/data/`: the wad, `egoposer/`; `build/assets/`).

## `src/carrier/`

- **(root):** infrastructure: `dllmain`, `init` (conf parsing, install order), `log`, `mod_data` (the carrier's directory and the mod's own data files), `crash_log` (the always-on crash report, [debugging.md](debugging.md#crash-reports)), `build_lock`, `window_report.hpp` (a 10 s stats window its owning thread logs when the poller asks).
- **`hooks/`:** the attachments to game code: hook objects, the callbacks that decode registers and stack, code patches, the D3D9 vtable hooks, and engine objects we register with the game (`body_controller`: a bone controller with a hand-built vtable; it decodes the engine's pose and hands it to `vr/full_body`; `vr_components`: our template components' stores and row readers, and the lookup `vr/` uses). `vr/` may call such a registration as a hook service.
  - `install.cpp` lists them in install order.
  - `site.hpp` creates hooks and refuses sites inside replaced originals, where a hook would silently never fire.
  - `reimpl.cpp` lists the reimplementations that replace originals; `entry.hpp` generates the entry each one is reached through from the original's `game/` declaration.
  - `shader_reimpl.cpp` is the same for shaders: the list of reimplemented shaders (`reimpl/shaders/`) and their substitution at `CreatePixelShader`.
  - Keeping this in one place makes the full set of patches to the game visible, and keeps VR code free of register-level detail.
- **`reimpl/`:** reimplemented game systems ([reimpl.md](reimpl.md)) and shaders (`reimpl/shaders/`, HLSL; [shaders.md](shaders.md)), written to read like the original through `game::` types and functions. They call `vr/` directly where they implement VR behavior, which is the reason for reimplementing something at all.
- **`vr/`:** the VR implementation as plain C++: the OpenXR session and its presentation ([xr_session.md](xr_session.md)), controller tracking (`tracking`: poses and the semantic input actions), the VR interactions (`interaction`: the engine-agnostic core that owns the hands, with its game side in `interaction_game`; `body_zones`: the head-relative zones of body-worn interactions; providers such as `weapons_provider` publish what can be grabbed and make the engine calls through their glue, `weapons` with the internal `weapons_engine.hpp`; `grab_rings` draws the indicators into the eye images, [interaction.md](interaction.md)), the VR UI stack (`hud`: 16:9 layout & capture; `gui_layers` / `gui_layer_targets`: table-driven per-layer widget targets rendered directly via `InvViewport.zw` + op-8 viewport remapping; `ui_stage`: single VR UI coordinator for update-thread pointer tick and render-thread overlay assembly; `ui_compositor`: generic stereo 3D overlay quad & laser compositor; `ui_pointer`: generic multi-surface dual-hand 3D raycast & engine mouse bridge; `vr_menu`: menu detection, tethered vertical panel & pad/stick/B/A routing; `pda_handheld`: left-hand 3D handheld PDA model, pause-time posing & screen routing; `hand_panels`: depth-tested `Space::World` hand panel quads for guns, secondaries, and supports), the game commands without a VR form as pad input (`controls`), the poser server link (`poser_link`), the tracked body (`full_body`: policy, placement, camera; `body_retarget`: the retarget and IK math, no dependencies), camera, view rewrite, eye images, render outputs and sizing, pacing, device parameters, shader constant tables.
  - Vector, quaternion and 4×4 matrix math lives in `vec_math.hpp` (header-only); camera matrices (view, projection, deltas) in `vp_camera`.
  - Entry points are named for the game event they handle (`on_<event>`).
  - It uses a few services the hooks provide (`hooks::frame_count()`, `device::blit_surfaces`, the device's direct shader paths).
- **`debug/`:** debugging tools, each behind a `debug_*` conf key (off by default): censuses, dumps, probes, tracers. They install their own hooks, and the 10 s report poller lives here.
  - Other code calls into them only through instrumentation taps that do nothing while the tool is off.
  - So switching a tool off never changes what the mod does.

## Dependencies as they stand

- `game/` depends on nothing in the carrier.
- `common/` depends on nothing. The launcher (`poser_names.h`), the carrier (`vr/poser_link`, `vr/body_timing`) and `poser/` include it; `poser/` uses nothing else of the project and the carrier nothing of `poser/` — they meet only through `common/`.
- The carrier uses nothing of `assets/` / `editor/` / `packager/` and they nothing of the carrier; they meet only through the packaged data.
- `hooks/` uses `vr/`, `reimpl/`, `game/` and the root.
- `reimpl/` uses `vr/`, `game/` and the root.
- `vr/` uses `game/`, the root and those hook services, and the reimplemented engine operations it invokes as the player (`reimpl/weapons/inventory_draw.hpp`: the player's equip, which differs from game code's).
- `debug/` uses anything.
- Only `hooks/` and `debug/` use SafetyHook. `grep -rl 'safetyhook\|SafetyHook' src/carrier | grep -v 'hooks/\|debug/'` lists only `CMakeLists.txt`.
- Debug taps appear in `hooks/`, `reimpl/` and `vr/`.

A new hand interaction (a wheel, a grenade, the PDA) is an `interaction::Provider` added to the list in `vr/interaction_game.cpp`: one state pass (`update`), the hand callbacks, and its engine calls in the provider or its glue. A body-worn one takes its zone from `vr/body_zones`. A new VR feature usually has its logic in `vr/`, its hook in `hooks/<feature>.cpp` and an entry in `hooks/install.cpp`. A reimplementation goes in `reimpl/<subsystem>/` with an entry in `hooks/reimpl.cpp`; a reimplemented shader goes in `reimpl/shaders/` with an entry in `hooks/shader_reimpl.cpp` and its compile line in `src/carrier/CMakeLists.txt`. Hooks that sat inside the replaced original become direct calls in it; the guard stops the game with a REFUSED line for any left over.
