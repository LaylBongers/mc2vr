# Build / test

## Build (win32)

```
cmake -B build/win32 -DCMAKE_TOOLCHAIN_FILE=cmake/i686-w64-mingw32.cmake
cmake --build build/win32 --parallel "$(nproc)"
```

→ `build/win32/bin/{mc2vr_launcher.exe,mc2vr_carrier.dll}`, and `build/data/mc2vr.wad` from `assets/` (needs Blender and a native C++ compiler, [mod_assets.md](mod_assets.md); target `mc2vr_wad` alone: `--target mc2vr_wad`). The game side is 32-bit; a native configure is refused.

### Asset packager

The wad is packed by `mc2vr_packager` (`src/assets/` + `src/packager/`, [asset_library.md](asset_library.md)), a program for the build host, while this configure cross-compiles for win32. The configure therefore drives a **nested native configure of `cmake/host_packager/` into `build/win32/host/`** (the host's default compilers, no toolchain file, `CC`/`CXX` unset, same generator, Release) and builds its `mc2vr_packager` target there. `cmake/host_packager` is a four-line project over `src/assets`' parent-project interface (the library only) plus `src/packager`; a host dir configured from another source is wiped and redone.

- **At configure time** (every configure, built first): the configure itself runs `mc2vr_packager sources` / `script-sources` (the .blend and .lua sources the asset files name, for the per-source custom commands), so the packager must exist before generation.
- **At build time**, the always-run target `mc2vr_packager_host` re-invokes that host build (a no-op when nothing changed; under make it joins the jobserver). Its byproduct is the executable, which the wad's custom command DEPENDS on: an edit in `src/assets` or `src/packager` relinks the packager and repacks the wad; an unchanged packager keeps its timestamp and repacks nothing.
- Not `src/assets`' standalone project: that one also configures the optional GTK4 editor; the wad build must not depend on it (nor on GTK4).
- Not chosen: `ExternalProject` (it doesn't track source changes without `BUILD_ALWAYS`, and builds at build time only, too late for the configure-time queries); making `launch.sh` / the README build `build/host` first (two commands for one wad, and a stale packager would go unnoticed).
- Known gap: a change to how the packager *lists* sources only takes effect at the next configure (asset-file edits re-configure anyway).

## Build (win64: the poser server)

```
cmake -B build/win64 -DCMAKE_TOOLCHAIN_FILE=cmake/x86_64-w64-mingw32.cmake
cmake --build build/win64 --parallel "$(nproc)"
```

→ `build/win64/bin/mc2vr_poser.exe`. Same root `CMakeLists.txt`: a 64-bit configure builds only `src/poser/` and its test ([poser_server.md](poser_server.md#build)). `-O3`; the forward pass with `-mavx2 -mfma` (runtime CPU check). Its data comes from `python3 tools/egoposer_export.py` (README), into `build/data/egoposer/`. `launch.sh` builds and exports what's missing, non-fatally.

## Build (host / win64: the asset library and packager)

```
cmake -S src/assets -B build/host
cmake --build build/host
```

→ `build/host/bin/mc2vr_packager` (`src/assets/`, `src/packager/`): the asset library's own standalone project, native Linux; for Windows the same with `-DCMAKE_TOOLCHAIN_FILE=cmake/x86_64-w64-mingw32.cmake` in its own build dir (`.exe`s). 64-bit only, a 32-bit configure is refused ([asset_library.md](asset_library.md#build)). For development; the wad build uses its own host dir ([Asset packager](#asset-packager)).

## Build (host: the asset editor)

```
./launch_editor.sh            # or: cmake -S src/assets -B build/editor && cmake --build build/editor
```

→ `build/editor/bin/mc2vr_editor` (`src/editor/`, [editor.md](editor.md)), in `src/assets`' standalone project. **GTK4 (≥ 4.10) and libepoxy are system dependencies found with pkg-config, never vendored**: without them the configure prints `mc2vr_editor: skipped (…)` and builds the rest; `launch_editor.sh` stops with a message. The win64 editor needs a MinGW GTK4 from the system / MSYS2 (OPEN).

## Editor / clangd

- The build exports `compile_commands.json`, with include paths inline instead of in the MinGW toolchain's response files; `.clangd` points at `build/win32`, except for `src/assets`, `src/packager` and `src/editor` (an `If: PathMatch:` block): those use the native build `build/editor` (`./launch_editor.sh` or `cmake -S src/assets -B build/editor`, which exports its own database and has the GTK include paths). Headers get the flags of a neighbouring source.
- clangd takes the cross target from the compiler name. `--query-driver=/usr/bin/*-w64-mingw32-*` in the editor's clangd arguments is optional.
- `clangd --check=<file>` reports `tweak: … FAIL` lines from its own refactoring self-tests. Those aren't diagnostics; real ones show as `[code] Line N:`.

## Build lock

The carrier stops the game (fatal) unless the game exe size + SHA-256 on disk match `src/carrier/build_lock.h`. Regenerate after re-RE'ing a different game build: `tools/gen-build-lock.sh <exe>`.

## HLSL shader compiler

Reimplemented shaders are compiled at build time with Microsoft's `d3dcompiler_43` (June 2010 DirectX redistributable), the same generation as the compiler behind the originals (9.19). It is run under Wine from the project's own prefix `.wine/` (gitignored; one-time setup in the README: `WINEPREFIX="$PWD/.wine" winetricks -q d3dcompiler_43`). The 32-bit DLL is `.wine/drive_c/windows/syswow64/d3dcompiler_43.dll`.

**Usage:** `mc2vr_hlsl(<target> <file.hlsl> ENTRY <fn> PROFILE ps_3_0 SYMBOL <name> [DEFINES …] [INCLUDES …])` (`cmake/hlsl.cmake`).
- It compiles the shader into `build/win32/generated/shaders/<name>.h`, a `mc2vr::shaders::<name>` `uint32_t` array. Include it as `#include "shaders/<name>.h"`.
- `#include`s resolve against the including file, then `INCLUDES`, and are tracked through a depfile.
- The driver is `tools/hlslc/` (Win32, run under Wine). It refuses Wine's built-in compiler.
- Configuring fails with the setup command if the DLL is missing. The prefix is `MC2VR_HLSL_PREFIX`, default `<repo>/.wine`.
- Each shader costs one Wine start (~1 s) when it is rebuilt.
- **Two builds at most per reimplemented shader:** classic `<name>` and modern `<name>_modern` (`DEFINES MC2VR_SHADING_MODERN=1`; [shaders.md](shaders.md#modern-shading-optional)). A heavy modern variant over SM3's temp limit is retried at another optimization level (`hlslc` reports it, e.g. `compiled with O1`).
- `hlslc` prints the compiler's message blob on success too (`hlslc: warnings:`), not only on failure. A full rebuild prints none.
- Guard test: `mc2vr_hlsl_test` (`tools/test/test_hlsl.cpp`). It checks that a compiled shader keeps the `if bN` bool-register branches.

Not Proton's built-in `d3dcompiler_47`: that is Wine's, backed by vkd3d-shader, which maps `bool` uniforms to float registers even with `register(bN)` (a test on 2026-11-13). The game's shaders branch statically on `bool` registers (`numPointLights` in b0–b3, `if bN`), uploaded with `SetPixelShaderConstantB`.

## Dependencies / tools

- SafetyHook v0.7.0 vendored in `vendor/safetyhook/` (amalgamated + Zydis, BSL-1.0, C++23).
- OpenXR SDK 1.1.54 vendored; the carrier uses its headers only and has no loader ([xr_session.md](xr_session.md)).
- Lua 5.1.5 vendored (`vendor/lua-5.1.5/`, float `lua_Number`; `README.mc2vr`): the core of the build-time script compiler `tools/luac` (`mc2vr_luac.exe`, run under Wine from the same prefix as `hlslc`; [mod_scripts.md](mod_scripts.md)). Nothing of it is linked into the carrier.
- zlib 1.4 (`vendor/zlib-1.4/`, deflate core) and toml++ v3.4.0 (`vendor/tomlplusplus/`, header-only) vendored, each with a `README.mc2vr`: the asset library ([asset_library.md](asset_library.md)).
- Vulkan-Headers 1.4.363 vendored (`vendor/vulkan-headers/`), headers only: the carrier takes Vulkan from the library DXVK loaded.
- `tools/analyze_dumps.py [dir]` — measures eye-pair dumps (`debug_eye_dump_frames=N`).
- `tools/test/test_vp_camera.cpp` — native g++ unit test for the camera math ([camera.md](camera.md)); build line in its header.
- `tools/test/test_call_shim.cpp` — the game call shim under Wine ([reimpl.md](reimpl.md)).
- `tools/test/test_game_entry.cpp` — the entry for replacements under Wine ([reimpl.md](reimpl.md#replacement)).
- `tools/test/test_hlsl.cpp` — the build-time HLSL pipeline under Wine (above).
- `tools/test/test_poser.cpp` (win64) — the poser server's features, forward pass and FK against the Python/PyTorch reference; `tools/test/test_poser_link.cpp` (win32) — the carrier link against the real server ([poser_server.md](poser_server.md#tests)).
- `tools/egoposer_export.py` — EgoPoser weights, rest skeleton and test vectors from `data/` into `build/data/egoposer/` (never committed; [poser_server.md](poser_server.md#files)).
- `tools/shader_iface.py <shader3.bin> [--modern]` — reimplemented shaders (classic builds; `--modern`: the modern builds) against the originals' interfaces ([shaders.md](shaders.md)).
- `tools/lua_dis.py` — the game's compiled Lua scripts: list, disassemble, compare ([reverse_engineering/gui_scripts.md](reverse_engineering/gui_scripts.md)); `mc2vr_packager check-scripts` — our scripts against the stock modules ([mod_scripts.md](mod_scripts.md#checking-a-transcription)).
- `tools/shader_equiv.py <shader3.bin> [--modern-finite]` — the same, numerically: original and ours emulated on random inputs (`--modern-finite`: the modern builds stay finite; [shaders.md](shaders.md)).
- `tools/diagrams/render_pipeline.py` → `docs/render_pipeline.svg`: one frame end to end, for people (publishing), not for agents. It's ~70 KB of layout; the facts it shows are in the notes.
