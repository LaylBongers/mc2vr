# Hand panels

One in-world panel slot per hand, showing that hand's widget render layer ([gui_layers.md](gui_layers.md)): a normal scene mesh beside the barrel or palm, depth-tested with the world, not drawn on top. `vr/hand_panels.cpp`; `on_frame()` runs from `interaction_game::on_player_update` after the steering wheel object, and `on_before_attachments()` runs from `weapons::on_before_attachments` after `full_body::on_pose` and before `AttachSys`.

Four panel types share the two per-hand slots (`kLeftHand`, `kRightHand`):
- **Gun** (`gun_left` / `gun_right`, 8 × 4 cm): barrel-relative beside each held VR slot gun (`Guns Left` / `Guns`). Live 2026-12-24 for right hand, 2026-12-29 for both hands.
- **Secondary** (`secondary`, 8 × 4 cm): head-facing billboard beside the palm holding a secondary item (`Explosives VR`: icon, ammo or C4 target count, localized name). Built 2026-12-30; awaiting live verification.
- **Support** (`support`, 16 × 8 cm): head-facing billboard beside the palm holding a support designator or display prop (`Support Menu VR`, driven by `MrxGuiHudSupportMenu.SyncVr`). Built 2026-12-30; awaiting live verification.

## Mechanism

- **Objects:** our from-scratch templates under `assets/templates/hand_panels/` (`Name` + `ModelName`, no physics; [mod_assets.md](mod_assets.md#hand-panels)), spawned with `World_SpawnObject` and flagged dynamic (`kSceneObjectDynamic`):
  - `MC2VR Gun Panel Left` `8000F000` → `mc2vr_gun_panel_left` `16786D77`
  - `MC2VR Gun Panel Right` `8000F002` → `mc2vr_gun_panel_right` `45BAF8F6`
  - `MC2VR Secondary Panel` `8000F00F` → `mc2vr_secondary_panel` `D409D6BD`
  - `MC2VR Support Panel` `8000F010` → `mc2vr_support_panel` `83C67192`
- **Selection per hand (`on_frame`):** active while `gui_layers::active()` (HMD in use) and player 0's human exists. Priority per hand:
  1. Visible VR slot gun (`weapons::gun_in_hand`, instance hidden bit clear) → `kGun` attached to the gun's muzzle hardpoint (weapon component `+0x34`).
  2. Held secondary (`weapons::held`, source `kSecondary`) with no live projectile (`held.projectile == 0`) → `kSecondary` attached to `kPalm[hand]`.
  3. Support item held in that hand (`support_slot::held_hand() == hand`) with no live projectile (`!support_slot::has_live_projectile()`) → `kSupport` attached to `kPalm[hand]`.
- **Cooking-projectile hiding:** when a thrown secondary or support designator spawns a live projectile into the palm, `want_kind` becomes `kNone` and the panel despawns (`cooking projectile`) so it never overlaps the throw; releasing/throwing restores normal hand state.
- **Two-phase attach:**
  - `on_frame()`: spawns/despawns on kind, parent, hidden, cooking, or layer-active transitions; writes `RuntimePhysicalLink` for `kGun` (local pose computed once per spawn from the muzzle's weapon-space matrix via `Object_GetHardpointLocalMatrix`); writes an initial link on spawn for `kSecondary`/`kSupport` so they never flash at origin.
  - `on_before_attachments()`: after `full_body::on_pose` and before `AttachSys`, recomputes each live `kSecondary`/`kSupport` panel's exact head-facing billboard pose in `kPalm[hand]` local space and writes `RuntimePhysicalLink` for zero-lag tracking.
- **On-demand layer rendering:** at the end of `on_frame()`, after spawning/removing panels for both hands, `hand_panels` builds a bitmask of `layer_for(p.kind, hand)` for every live panel (`p.handle != 0`) and calls `gui_layers::set_wanted_mask(mask)`. Because `on_frame()` runs before `GuiMgr_DrawViewWidgets`, a newly spawned panel's layer renders immediately on frame 0 (no blank flash), and an unheld/removed panel's layer immediately stops emitting and rendering while its tagged widgets stay suppressed from the head-locked HUD.
- **Removal & recovery:** removed (`PhysicalLink_DetachChild`, `Object_DestroyPickup`) when the item leaves the hand, kind/parent changes, the gun hides (seats), a projectile cooks, or layers go inactive. One removed by the engine itself (teardown, load) is noticed by its handle no longer matching `SceneObject` + expected `model_hash` and forgotten; a wanted panel respawns after 90 frames.
- **Saves:** nothing of ours is saved (the save lists weapons via `LuaHuman_GetAllWeapons`, [weapons.md](weapons.md)), and a load tears the world down.
- **Fatal:** a wanted panel model in no mounted package (`ResourcePackages_GetAssetState` = `0xff`: `mc2vr.wad` missing or stale), checked once per model at first spawn.

## Placement

- **Gun panels (barrel-relative, weapon space):** weapon space is right-handed ([first_person_camera.md](first_person_camera.md)): barrel b = muzzle +Z (`Pose_Forward`), up u = weapon +Y orthogonalized to b, left l = u × b (+X is the gun's left). Position = muzzle − b·`gun_panel_back` + s·`gun_panel_side` + u·`gun_panel_up`, with s = l for right hand, −l for left hand (toward the body). Orientation: model +Z (front) = −b (toward the shooter), +Y = u, +X = −l (viewer's right), expressed in muzzle local space.
- **Secondary & support panels (head-facing palm billboard):** head position comes from `full_body::stage_frame` (`palm_pos + rotate(stage_to_world, head - grip) * scale`) when tracked, else `Bone_Head`. The panel sits beside `kPalm[hand]`, offset inward toward the viewer's centerline and slightly up (`0.11 m` inward / `0.05 m` up for secondary; `0.15 m` inward / `0.06 m` up for support), oriented directly toward the head (`+Z` toward eye, `+X` = world up × `+Z`, `+Y` = `+Z` × `+X`) and transformed into the orthonormalized `kPalm[hand]` local frame.
- **Model** (`assets/models/gun_panel.blend`, generated by `tools/blender_make_gun_panel.py`): an 8 × 4 cm quad in XY, centred, facing +Z, UV (0,0) top left in engine UVs; one-sided (back culled). `mc2vr_support_panel` applies `scale = 2.0` (16 × 8 cm).
- **Materials** (`assets/models/mc2vr_{gun_panel_left,gun_panel_right,secondary_panel,support_panel}.toml`): `PgDiffEmisFP`, textures `[layer, layer]` (`s0` alpha, `s1` emissive), diffuse/specular/ambient 0, emissive 1, flags `alpha_blend` + `premultiplied` (`ONE / INVSRCALPHA`, translucent pass: depth test, no z-write, no shadow). Output: premultiplied emissive colour + target alpha ([asset_pipeline.md](reverse_engineering/asset_pipeline.md#model), MTRL).

## Per-hand data

The engine's HUD publishers feed one current gun (which flips between hands under VR) and lack explosive GUID / detonator target counts. While per-hand data applies (`weapons::hud_hand_guns`: HMD in use, owner is the VR player), our reimplemented publishers ([reimpl.md](reimpl.md)) supply per-hand gun data and VR explosive extras for `MrxGuiHudAmmoCountersNew` (`Guns`, `Guns Left`, `Explosives VR`, [mod_scripts.md](mod_scripts.md)); without the HMD nothing new is published and stock vars are unchanged.

- `GuiAmmoUpdate` (`AmmoState_PollChanged` / `AmmoState_PublishVars`):
  - Per-hand gun vars: `LeftHandCurrentAmmo`, `LeftHandStoredAmmo`, `LeftHandClipSize`, `RightHandCurrentAmmo`, `RightHandStoredAmmo`, `RightHandClipSize` (the `Primary*` meanings and scaling for each hand's gun; omitted/nil for an empty hand).
  - Trigger-class secondaries (C4 Detonator): while per-hand data applies, `ExplosivesStoredAmmo` carries `Secondary_TriggerTargets` (live target count) with `ExplosivesCurrentAmmo = 0`.
- `GuiWeaponEquippedUpdate` (`HudWeapons_PollChanged` / `Reticle_UpdateState`):
  - Per-hand gun vars on every event while per-hand data applies: `uLeftHandGun`, `uLeftHandGunGuid`, `uRightHandGun`, `uRightHandGunGuid` (matching `uNewCurrentGun` / `uNewCurrentGunGuid`; empty hand = number `0` and guid `0`).
  - Secondary GUID: the secondary dirty branch also publishes `uNewCurrentExplosiveGuid` (the secondary weapon handle, for `Explosives VR`'s localized weapon name).
- **Re-publish:** the engine creates one publisher per script subscription (`LuaEvent_Create` → `FUN_005eb420`, recycled per event type), each caching its last published state. Our factories (`AmmoState_Create`, `ReticleState_Create`) allocate the stock struct followed by VR members (`AmmoStateVr`, `ReticleStateVr`), so each poll compares against its own instance state:
  - `AmmoState_PollChanged` reports a change when either hand's gun/values change or per-hand mode toggles.
  - `HudWeapons_PollChanged` sets `kReticleDirtyCurrent` when either hand's gun, per-hand mode, or hand-aim state changes, and also sets `kReticleDirtySecondary` when per-hand mode (`hands_applies`, i.e. HMD on/off) toggles so `Explosives` / `Explosives VR` re-sync visibility and name.
- **Logs:** `hud ammo: state <p> per-hand on|off, L gun … c/s clip …, R gun …` and `hud weapons: state <p> per-hand on|off, L gun …, R gun …` (first 40 each); every 10 s `hud ammo: window created N (total), per-hand changes, publishes caused only by them` and `hud weapons: window per-hand changes, hand-aim changes`.

## Conf

`gun_panel_back` (m, default 0.25, −0.3..1.0), `gun_panel_side` (m, default 0.07, −0.3..0.3), `gun_panel_up` (m, default 0, −0.3..0.3). Applies to gun panels at spawn.

## Logs

`hand panels: <hand> gun panel <handle> (<model>) spawned on gun … muzzle <hash> …`; `hand panels: <hand> <secondary|support> panel <handle> (<model>) spawned on human … palm <hash> …`; `… removed from <parent> (<why>)`; `… is gone (removed by the engine); forgotten`; `… gun … has no muzzle hardpoint`; every 10 s `hand panels: window attached frames L= R= | spawns removes lost failed | now L <kind> … R <kind> …`.

## OPEN

- **Live verification (built 2026-12-30):** verify `secondary` (`Explosives VR`: icon, ammo/C4 target count, localized name, cooking hide) and `support` (`Support Menu VR`: scrolling, status icons, fuel/stockpile, refusal reasons, cooking hide, billboard legibility and zero-lag tracking across head/hand motion).
- **Per-gun placement (proposal):** a hardpoint `HP_VR_Panel` authored on a gun's model (parented to the muzzle node) could override the shared muzzle-relative rule; the conf offsets would then tune only the fallback.
- **Exposure:** the emissive output passes through auto-exposure and tonemapping (dimmer in bright daylight, brighter at night). Idea: scale emissive by inverse exposure from `vr/adaptation.cpp`.
- Modern shading applies `lin()` to the emissive texel (premultiplied edges darken slightly), and atmospheric inscatter adds over the quad (negligible at arm's length).
- Whether the dynamic-object sweep ever removes a grandchild of the player (shows as `lost` + respawn after 90 frames); whether every gun's muzzle hardpoint has +Z along the barrel.
- **Cloned HUD subtrees and by-name lookups:** `Guns Left`, `Explosives VR`, and `Support Menu VR` (`assets/scripts/MrxGuiHudLayout2.lua`) suffix all child names (` Left` / ` VR`) so stock by-name lookups (`Guns`, `Current Gun`, `Explosives`, `Support Menu`) keep finding the stock widgets.
