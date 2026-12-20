# Build / test

## Build (win32)

```
cmake -B build/win32 -DCMAKE_TOOLCHAIN_FILE=cmake/i686-w64-mingw32.cmake
cmake --build build/win32 --parallel "$(nproc)"
```

→ `build/win32/bin/{mc2vr_launcher.exe,mc2vr_carrier.dll}`. The game side is 32-bit; a native configure is refused.

## Build (win64: the poser server)

```
cmake -B build/win64 -DCMAKE_TOOLCHAIN_FILE=cmake/x86_64-w64-mingw32.cmake
cmake --build build/win64 --parallel "$(nproc)"
```

→ `build/win64/bin/mc2vr_poser.exe`. Same root `CMakeLists.txt`: a 64-bit configure builds only `src/poser/` and its test ([poser_server.md](poser_server.md#build)). `-O3`; the forward pass with `-mavx2 -mfma` (runtime CPU check). Its data comes from `python3 tools/egoposer_export.py` (README). `launch.sh` builds and exports what's missing, non-fatally.

## Editor / clangd

- The build exports `compile_commands.json`, with include paths inline instead of in the MinGW toolchain's response files; `.clangd` points at `build/win32`.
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
- Vulkan-Headers 1.4.363 vendored (`vendor/vulkan-headers/`), headers only: the carrier takes Vulkan from the library DXVK loaded.
- `tools/analyze_dumps.py [dir]` — measures eye-pair dumps (`debug_eye_dump_frames=N`).
- `tools/test/test_vp_camera.cpp` — native g++ unit test for the camera math ([camera.md](camera.md)); build line in its header.
- `tools/test/test_call_shim.cpp` — the game call shim under Wine ([reimpl.md](reimpl.md#tests)).
- `tools/test/test_game_entry.cpp` — the entry for replacements under Wine ([reimpl.md](reimpl.md#tests)).
- `tools/test/test_hlsl.cpp` — the build-time HLSL pipeline under Wine (above).
- `tools/test/test_poser.cpp` (win64) — the poser server's features, forward pass and FK against the Python/PyTorch reference; `tools/test/test_poser_link.cpp` (win32) — the carrier link against the real server ([poser_server.md](poser_server.md#tests)).
- `tools/egoposer_export.py` — EgoPoser weights, rest skeleton and test vectors into `data/egoposer/` (never committed; [poser_server.md](poser_server.md#files)).
- `tools/shader_iface.py <shader3.bin> [--modern]` — reimplemented shaders (classic builds; `--modern`: the modern builds) against the originals' interfaces ([shaders.md](shaders.md)).
- `tools/ps_census_families.py <ps_census.csv> <shader3.bin>` — a `debug_ps_census=all` run's shaders ranked by family. Each hash is mapped to its original name (or to our reimplementation), grouped without the light-variant suffixes, with its share of pixels and its shadow taps ([shaders.md](shaders.md)). Run the census with `shadow_resolution=1024`, so the receivers' hashes match the container.
- `tools/shader_equiv.py <shader3.bin> [--modern-finite]` — the same, numerically: original and ours emulated on random inputs (`--modern-finite`: the modern builds stay finite; [shaders.md](shaders.md)).
- `tools/diagrams/render_pipeline.py` → `docs/render_pipeline.svg`: one frame end to end, for people (publishing), not for agents. It's ~70 KB of layout; the facts it shows are in the notes. Re-run it after notes change what it shows.
