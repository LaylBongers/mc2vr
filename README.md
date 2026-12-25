# Mercenaries 2 VR Project

Adding full-featured VR support to the game "Mercenaries 2: World in Flames", through reverse
engineering.

> This project is almost entirely implemented by AI agents, and in its current state extremely
> fragile. I don't recommend even attempting to use it just yet. Write-up, coming soon!

## Features

Options are set in `mc2vr.conf` (deployed to `<game dir>/mc2vr/`; see `conf/mc2vr.conf` for every
key and its default).

**VR**

- Stereo rendering in the headset through OpenXR (SteamVR), with head tracking. Each eye gets its own
  view, rendered at the headset's recommended resolution (`render_size`).
- Culling and level of detail cover the headset's full field of view, so nothing pops in at the edges.
- The HUD is a head-locked panel (`hud_distance`, `hud_size`). World markers such as vehicle entry,
  pickups and objectives sit at their real depth in each eye (`marker_size`).
- First-person on foot: the camera sits at the character's eyes (`first_person`,
  `first_person_eye_height`, `first_person_eye_forward`). Vehicles keep their cameras.
- VSync, motion blur, and depth of field are off in VR.

**On-Foot**

- Full motion control weapons handling: Pick up weapons from the ground using grab gestures. Aim
  using motion control input. Fire using the trigger on the hand that's holding the grip.
- Dual-wielding: Hold one gun in each hand. Shoot them at the same time.
- Aim-down-sight adjustments for VR: Weapons that have a front grip default to normal precision,
  then aiming precision if you hold them with both hands. Anything without a front grip defaults to
  aiming precision.

**GUI**

- VR tweaks: No crosshair on main HUD.
- Ammo counters on weapons: Ammo counters are removed from the main HUD and instead rendered
  attached to weapons in-world.

**Graphics**

- Rendering fixes: working MSAA (`msaa`), anisotropic filtering (`anisotropic_filtering`),
  correct normal maps, unclamped direct lighting, linear HDR bloom, eye adaptation and colour range,
  clouds clipping fixed.
- Improved sun shadows: stable cascades, filtering on every surface, smooth cascade transitions,
  footprint-adaptive PCF (stable thin shadows at grazing angles).
- Higher shadow resolution (`shadow_resolution`, 2048 by default; the game's is 1024).
- Modern look (`shading=modern`, the default): physically based materials with GGX specular, Fresnel,
  Burley diffuse and image-based reflections, keeping the game's own reflective materials, lit in
  linear light with an energy-conserving bloom; fire and explosions are emissive. `shading=classic`
  gives the game's own shading and post-processing (with the fixes above).

## Setup

For VR support, the launch script in this project is set up to launch the game under Proton, with
SteamVR as the OpenXR runtime.

1. Copy "launch.conf.example" to "launch.conf", and fill in the missing details: the location of
   your game install, and the location of Steam.
2. Register SteamVR's 32-bit OpenXR runtime, once. The game is 32-bit, and SteamVR on Linux only
   registers its 64-bit runtime:

   ```sh
   ln -s ~/.local/share/Steam/steamapps/common/SteamVR/steamxr_linux32.json \
         ~/.config/openxr/1/active_runtime.i686.json
   ```

   Adjust the SteamVR path if your Steam library is elsewhere. If this is missing, the launcher
   log (`mc2vr_launcher.log`) prints the exact command for your system.
3. Install Microsoft's HLSL compiler into the project's own Wine prefix, once. The mod's shaders
   are compiled at build time with `d3dcompiler_43` (June 2010 DirectX redistributable):

   ```sh
   WINEPREFIX="$PWD/.wine" winetricks -q d3dcompiler_43
   ```
4. Install [Blender](https://www.blender.org/) (e.g. `pacman -S blender`), a build dependency: the
   build exports the mod's models from `assets/*.blend` and packs them into `build/data/mc2vr.wad`.
   CMake finds `blender` on the `PATH` (or pass `-DBLENDER_EXECUTABLE=<path>`).
5. Run `./launch.sh`. It builds what's missing, deploys to `<game dir>/mc2vr/` and starts the
   game. Logs land next to the deployed files. After editing `assets/`, rebuild with
   `cmake --build build/win32`.

To play without VR, run `./launch_novr.sh`: the same Proton setup, without the mod.

### Full-body pose models (first person)

First person poses the player's body from the headset and controllers with
[EgoPoser](https://github.com/eth-siplab/EgoPoser). It needs two third-party files that this
project can't redistribute. Both are licensed for non-commercial research, education and artistic
use only. Put them in the project's `data/` directory, which git ignores:

```
data/
  egoposer/egoposer.pth     the EgoPoser checkpoint
  smplh/male/model.npz      the SMPL+H male body model (AMASS version)
```

1. **EgoPoser checkpoint.** Open the pretrained models folder linked from the EgoPoser README
   ([Google Drive](https://drive.google.com/drive/folders/1b0tc4T8z6vasy7AksYlfw--6dWfzH8wT)),
   download `egoposer.pth` (not `egoposer_handtracking.pth`), and save it as
   `data/egoposer/egoposer.pth`.
2. **SMPL+H body model.** Register at [mano.is.tue.mpg.de](https://mano.is.tue.mpg.de/) and accept
   the licence. Under Downloads, get **"Extended SMPL+H model (used in AMASS project)"**
   (`smplh.tar.xz`). Extract the directory to `data/smplh`.
3. **Export them for the poser server.** With Python 3, `torch` and `numpy` installed:

   ```sh
   python3 tools/egoposer_export.py
   ```

   This writes `egoposer.weights`, `rest_joints.bin` and `reference.bin` to
   `build/data/egoposer/`. They are derived from the licensed files, so they are never committed
   either. `./launch.sh` runs the export itself when the outputs are missing, and deploys them
   next to the 64-bit poser server it builds.

## Ghidra

The majority of the reverse engineering effort in this project is done through ghidra.
Ghidra files are impractical to check in to git, so instead we provide symbols in CSV format, and
data types in C header format.

Note: These are not yet available.
