# Mercenaries 2 VR Project

Adding full-featured VR support to the game "Mercenaries 2: World in Flames", through reverse
engineering.

> Article on my website, coming soon!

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

**Editor & Packager**

- Inspect stock assets: Browse the game's stock assets, view 3D models and textures, and their
  properties.
- Create and overwrite assets: Extensive asset overwrite system, with inheritance and templated
  change sets.

## Setup

### Preparing the Game

This project is built off Mercenaries 2: World in Flames 1.1, with a third party patch to the
executable that unpacks SecuROM.

I cannot tell you where to find this. I cannot tell you what it's called. I will not help you find
this in private messages either. You need to find a legitimate copy of the game, and then apply
this third party patch yourself.

You can verify you have the right patch by checking Mercenaries2.exe against the following SHA-256
hash:
```
7a348847e103d71e8c17e7a51a0f3b4d4422e0c9cb46ec6acc9fe5e4e6be36b5
```

### Pre-compiled Binaries

Not yet available.

### Running from Code

For VR support, the launch script in this project is set up to launch the game under Steam Proton.

1. Copy "launch.conf.example" to "launch.conf", and fill in the missing details: the location of
   your game install, and the location of Steam.
2. Install Microsoft's HLSL compiler into the project's own Wine prefix, once. The mod's shaders
   are compiled at build time with `d3dcompiler_43` (June 2010 DirectX redistributable):

   ```sh
   WINEPREFIX="$PWD/.wine" winetricks -q d3dcompiler_43
   ```
3. Install [Blender](https://www.blender.org/).
4. Follow the EgoPoser instructions below.
5. Run `./launch.sh`.

To play without the mod enabled, run `./launch_novr.sh`.

To edit the mod's assets, run `./launch_editor.sh` (needs GTK4 and libepoxy from your distribution; see
`docs/editor.md`).

### EgoPoser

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

## FAQ

#### How?

This project was made using AI tooling for both reverse engineering and coding. That's why it's in
such a rough shape. I'm hoping to do a full re-write that pulls out major systems, such as a the
modding framework itself, the modern rendering path, and the asset editor, into higher quality
separate projects.

#### Will this work on Windows?

Almost certainly. But even on Windows, DXVK is mandatory. It's required for synchronization with the
VR compositor, and the reverse-Z floating point depth buffer.

#### Where can I throw money at you to force you to do more of this?

The best way to encourage me to work more on my modding projects is to make it financially viable
for me to focus on it, by donating to my patreon!

[![Patreon](https://img.shields.io/badge/Patreon-F96854?style=for-the-badge&logo=patreon&logoColor=white)](https://www.patreon.com/celphase)

#### Why?

I don't understand the question.

## Ghidra

The majority of the reverse engineering effort in this project is done through ghidra.
Ghidra files are impractical to check in to git, so instead we provide symbols in CSV format, and
data types in C header format.

Note: These are not yet available.
