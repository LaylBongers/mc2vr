# Hand panels

One floating in-world panel slot per hand, showing that hand's widget render layer ([gui_layers.md](gui_layers.md)): rendered by `vr/ui_compositor` via `vr/ui_stage` as an exposure-free, hardware MSAA reversed-Z depth-tested `Space::World` quad beside the barrel or palm. No dummy `World` entities, no `.model`/template assets, and no HDR auto-exposure/tonemap darkening. `vr/hand_panels.{hpp,cpp}`; `on_frame()` runs from `interaction_game::on_player_update` after the steering wheel object, and `on_before_attachments()` runs from `weapons::on_before_attachments` after `full_body::on_pose` and before `AttachSys`.

Four panel types share the two per-hand slots (`kLeftHand`, `kRightHand`):
- **Gun** (`gun_left` / `gun_right`, 8 × 4 cm): barrel-relative beside each held VR slot gun (`Guns Left` / `Guns`).
- **Secondary** (`secondary`, 8 × 4 cm): head-facing billboard beside the palm holding a secondary item (`Explosives VR`: icon, ammo or C4 target count, localized name).
- **Support** (`support`, 16 × 8 cm): head-facing billboard beside the palm holding a support designator or display prop (`Support Menu VR`, driven by `MrxGuiHudSupportMenu.SyncVr`, with Cash & Fuel bar).

## Mechanism

- **Selection per hand (`on_frame`):** active while `gui_layers::active()` (HMD in use) and player 0's human exists. Priority per hand:
  1. Visible VR slot gun (`weapons::gun_in_hand`, instance hidden bit clear) → `kGun`.
  2. Held secondary (`weapons::held`, source `kSecondary`) with no live projectile (`held.projectile == 0`) → `kSecondary`.
  3. Support item held in that hand (`support_slot::held_hand() == hand`) with no live projectile (`!support_slot::has_live_projectile()`) → `kSupport`.
- **Cooking-projectile hiding:** when a thrown secondary or support designator spawns a live projectile into the palm, `want_kind` becomes `kNone` and the panel hides so it never overlaps the throw; releasing/throwing restores normal hand state.
- **On-demand layer rendering:** at the end of `on_frame()`, `hand_panels` sets each of its four layers (`kGunLeft`, `kGunRight`, `kSecondary`, `kSupport`) via `gui_layers::set_layer_wanted(layer, wanted)`. Because `on_frame()` runs before `GuiMgr_DrawViewWidgets`, a newly wanted panel's layer renders immediately on frame 0, and an unwanted panel's layer stops emitting while its tagged widgets stay suppressed from the head-locked HUD. When no panels are wanted, an empty snapshot is published immediately.
- **Zero-lag pose & lock-free handoff (`on_before_attachments` → `ui_stage`):** after `full_body::on_pose` writes this frame's palm bones and before `AttachSys`, `on_before_attachments()` computes each active panel's exact world-space `WorldQuad` (`layer`, `center`, `right`, `up`, half-extents, `one_sided = true`) and publishes the `Snapshot` via a lock-free seqlock (`hand_panels::latest`). On the render thread in pass 1, `ui_stage` reads the snapshot, looks up each drawn layer's render target (`gui_layer_targets::drawn` / `texture`, no engine texture registration needed), and queues it to `ui_compositor` as a `Space::World` quad (`depth_test = true`, `one_sided = true`).
- **Compositing (`vr/ui_compositor.cpp`):** `Space::World` quads project through `view_rewrite::pass_eye_camera()` (camera-relative subtraction in `double` before float conversion to prevent kilometer-coordinate jitter) in Pass A (ahead of `Space::Stage`/`Space::View` overlays and laser beams), with premultiplied alpha blending, `D3DRS_MULTISAMPLEANTIALIAS = TRUE`, `D3DCULL_CCW` backface culling (`one_sided`), and read-only depth testing against the MSAA reversed-Z scene depth buffer (`render_outputs::depth()`, logical `D3DCMP_LESSEQUAL` flipped to `GREATEREQUAL` by `hooks/depth_state.cpp`). Compositing post-tonemap onto the eye front surface avoids HDR auto-exposure darkening, linear-space premultiplied-edge darkening, and atmospheric inscatter.
- **Saves / world state:** no world entities are spawned, so nothing enters saves or dynamic-object sweeps, and no `.model`/template assets exist.

## Placement

- **Gun panels (barrel-relative, zero-lag):** weapon space is right-handed ([first_person_camera.md](first_person_camera.md)): barrel b = muzzle +Z (`Pose_Forward`), up u = weapon +Y orthogonalized to b, left l = u × b (+X is the gun's left). Local position = muzzle − b·`gun_panel_back` + s·`gun_panel_side` + u·`gun_panel_up`, with s = l for right hand, −l for left hand (toward the body); orientation `right = −l`, `up = u` (front `right × up = −b`, facing back along the barrel toward the shooter). Composed directly from this frame's `palm_world × RuntimePhysicalLink->local × weapon_pose` so the quad tracks this frame's `full_body::on_pose` palm bones even before `AttachSys` updates the gun's world pose (falling back to `Object_GetHardpointWorldMatrix(gun, muzzle)` if no link is found).
- **Secondary & support panels (head-facing palm billboard):** head position comes from `full_body::stage_frame` (`palm_pos + rotate(stage_to_world, head - grip) * scale`) when tracked, else `Bone_Head`. The panel sits beside `kPalm[hand]`, offset inward toward the viewer's centerline and slightly up (`0.11 m` inward / `0.05 m` up for secondary; `0.15 m` inward / `0.06 m` up for support), oriented directly toward the head (`pz = normalize(head − panel_pos)`, `right = world_up × pz`, `up = pz × right`).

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

`gun_panel_back` (m, default 0.25, −0.3..1.0), `gun_panel_side` (m, default 0.07, −0.3..0.3), `gun_panel_up` (m, default 0, −0.3..0.3). Applies to gun panels every frame.

## Logs

`hand panels: <hand> hand gun <handle> has no muzzle hardpoint (<hash>): no panel` (once per gun); every 10 s `hand panels: window active frames L= R= | gunFallback= failed= | now L <kind> (<parent>), R <kind> (<parent>)`.

## OPEN

- **Live verification:** verify MSAA reversed-Z depth-tested `Space::World` compositing across gun/palm motion, `secondary` (`Explosives VR`: icon, ammo/C4 target count, localized name, cooking hide), and `support` (`Support Menu VR`: scrolling + uniform squish-collapse fix, Cash & Fuel bar, status icons, refusal reasons, cooking hide).
- **Per-gun placement (proposal):** a hardpoint `HP_VR_Panel` authored on a gun's model (parented to the muzzle node) could override the shared muzzle-relative rule; the conf offsets would then tune only the fallback. Whether every gun's muzzle hardpoint has +Z along the barrel is unchecked.
- **Cloned HUD subtrees and by-name lookups:** `Guns Left`, `Explosives VR`, and `Support Menu VR` (`assets/scripts/MrxGuiHudLayout2.lua`) suffix all child names (` Left` / ` VR`) so stock by-name lookups (`Guns`, `Current Gun`, `Explosives`, `Support Menu`) keep finding the stock widgets.
