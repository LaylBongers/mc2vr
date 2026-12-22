// Weapon census (mc2vr.conf debug_weapon_census=on; docs/weapons.md OPEN 1):
// the runtime facts the VR weapon design still needs, in one gameplay run.
//
//   - Slot watch: the weapon paths' `jmp [slot]` thunks (file-level VM stubs,
//     stolen-instruction slots, native forwarders), file vs runtime value,
//     logged at the first window and on every change (the full per-window
//     rescan of every slot is debug_vm_dump's).
//   - Inventory: the primary player's RuntimeInventory fields, logged on
//     change (Player_SetContextAction call site gives the player).
//   - Held weapon: on change and once per window, its RuntimeWeapon /
//     weapon-component / Equipment / WeaponProjectileBase fields, the
//     SceneObject flag byte (+0x1a), and the hardpoint probe:
//     Object_GetHardpointWorldMatrix for the hand hardpoint (Equipment
//     EquipRemoteHardpoint) and for candidate bone names, the weapon's grip and
//     muzzle in world and weapon space, and the weapon's pose-store pose.
//   - Context target: when the prompt offers a weapon (action 2/3), the
//     target's ammo, type, handle class and SceneObject flags (enemy-drop ammo;
//     the cleanup bit).
//   - Trigger latency: per RT press, the frames to the human-state aim-ready
//     bit and to the first Weapon_Fire of the held weapon; stance while held.
//   - Weapon_Fire callers: return address and weapon handle per window.
//   - Attachment queue: whether the player's human is among the queued roots
//     at AttachSys_DispatchTasks each frame.
//   - EquipmentLink_OnLoaded: logged with frame, subject and caller when it
//     runs (MidHook on its entry).
//
// Observe-only apart from the hardpoint getters it calls (read-only engine
// queries, on the update thread before WeaponSystem_FrameUpdate).
#pragma once

namespace mc2vr::weapon_census {

// debug_weapon_census=on|off (default off). False on bad input.
bool set_enabled(const char *value);

// Installs the MidHooks when enabled.
void install();

// 10 s window report (render_dump's poller).
void report_window();

} // namespace mc2vr::weapon_census
