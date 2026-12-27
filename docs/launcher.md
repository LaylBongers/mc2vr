# Launcher

`mc2vr_launcher.exe` — win32 i386, runs in-prefix via Proton. `./launch.sh` builds both trees incrementally on every launch (configuring a tree the first time; the win32 build includes the mod wad), exports the EgoPoser data if missing (all required; any failure stops the launch), deploys to `<GAME_DIR>/mc2vr/` (`cp -u` binaries and `data/` files; the conf only if absent — the deployed `mc2vr.conf` is never overwritten, edit it in place; the carrier stops without it) and runs under Proton. Logs land in the deploy dir: `mc2vr_{launcher,carrier,poser}.log`. Build: [build.md](build.md). Debugging a run: [debugging.md](debugging.md).

## Architecture

```
launch.sh → mc2vr_launcher.exe (i386) → CreateProcess game SUSPENDED
  → start mc2vr_poser.exe (x86_64) --game-pid ([poser_server.md](poser_server.md))
  → inject mc2vr_carrier.dll ([carrier.md](carrier.md))
  → carrier installs its hooks ([hooks.md](hooks.md)) → resume game
```

- The game, launcher and carrier are 32-bit; OpenXR runs inside the game ([xr_session.md](xr_session.md)). The one 64-bit process is the poser server (required), talking to the carrier over shared memory ([poser_server.md](poser_server.md)).
- Game image can't relocate, base fixed `0x00400000` — all hook VAs are literal runtime addresses.
- DXVK runtime in this prefix (D3D9 → Vulkan → RADV): all hooked objects/vtables are DXVK implementations; same COM contract, expect quirk-level behavior differences.

## Launch sequence

1. Resolve paths from deploy location (`<game dir>/mc2vr/`).
2. Under Wine: check that a 32-bit process finds a 32-bit OpenXR runtime (fatal if it would land on a 64-bit one; logs the one-time fix), then publish the Wine VR registry (`vr_registry.c`, a direct call) ([openxr_proton.md](openxr_proton.md) items 2 and 4). Set `DXVK_CONFIG` (below).
3. Delete stale `mc2vr_carrier.log`, then `CreateProcessW` the game `CREATE_SUSPENDED`. No exe-base check here (a suspended process has no module list yet) — the carrier verifies base + build lock in-process.
4. Start the poser server (`mc2vr_poser.exe --game-pid <pid>`, same prefix, `CREATE_NO_WINDOW`); it exits with the game. The launcher waits for its ready event (30 s) before injecting and resuming; a missing exe, a failed start, an exit or a timeout is fatal and the game is terminated ([poser_server.md](poser_server.md#lifecycle)).
5. Inject the carrier: `CreateRemoteThread` + `LoadLibraryW` into the suspended process. Works under Proton and plain Wine.
6. Wait for the carrier log line `early init done` (attach finished), then `ResumeThread`. If it never appears, the game is killed, not resumed; a carrier `FATAL` (build lock, hook install, missing conf) ends the game itself, and the launcher stops waiting when it exits.

## DXVK configuration

The launcher sets `DXVK_CONFIG` in its own environment before `CreateProcessW` (`dxvk_config_init`), and the game inherits it: `d3d9.useD32forD24 = True`, appended with `;` to a value already set. DXVK reads `DXVK_CONFIG` when the game creates its D3D9 object, on top of any `dxvk.conf` (the working directory's, or `DXVK_CONFIG_FILE`); Proton sets neither. The option maps every 24-bit depth format (D24S8, D24X8, DF24, INTZ) to a float one, `D24S8` → `VK_FORMAT_D32_SFLOAT_S8_UINT`, on every GPU rather than only where D24 is unsupported (RADV). Reversed-Z needs it; the carrier checks the scene depth's format and stops otherwise ([depth_precision.md](depth_precision.md)). In the launcher rather than `launch.sh`, so every launch through the launcher gets it. Log: `DXVK_CONFIG=…`.

Hooks are live before the game's first instruction (**early attach**, proven under Proton 2026-10-04: attach completes ~250 ms after start, game resumes, first frame ~80 ms later; the device is hooked at its creation ([carrier.md](carrier.md)), zero SecuROM reaction). Because we run before `Direct3DCreate9`/`CreateDevice`, creation params are changeable pre-boot — the [pacing](pacing.md) vsync unlock uses this.
