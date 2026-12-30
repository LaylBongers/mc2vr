// AmmoState_PollChanged (0x005ee1a0) / AmmoState_PublishVars (0x005ee710) —
// reimplementation.
//
// STATUS: transcribed (2026-12-24) from the disassembly; not live-verified yet.
// Ghidra plates: AmmoState_PollChanged, AmmoState_PublishVars. Notes:
// docs/hand_panels.md "Per-hand data", docs/reverse_engineering/gui_scripts.md.
// Originals: slots +8 / +0xc of the GuiAmmoUpdate publisher (game::AmmoState),
// thiscall, ret 8. The poll reads the owner's primary (the runtime inventory's
// gun in hand, else Inventory_PickNextPrimary; in the mounted / row case
// inventory +8 plus its linked sub-weapons' clips), holstered primary and
// explosive, tells the keyboard LCD applet (0x00ed2b14) about the primary and the
// explosive, and stores the values when they changed. The publish pushes them
// as key/value pairs and packs them into the event's table. Entries:
// game::AmmoState_PollChanged / AmmoState_PublishVars (hooks/reimpl.cpp).
//
// AmmoState_Create (0x005ee980) is reimplemented too: it allocates the stock
// object followed by the VR members (AmmoStateVr), set like the stock fields.
// Each publisher caches what it last published in its own object, as the
// stock fields do (the engine runs one per script subscription,
// game/hud.hpp "script event publishers").
//
// VR (weapons::hud_hand_guns: the HMD in use, the VR player's HUD): the poll
// also reads each hand's VR slot gun with the stock primary read and reports
// a change when it differs from the object's VR members (a hand's gun or its
// values, per-hand data starting or stopping), so the event goes out again;
// the publish adds
// LeftHand/RightHand CurrentAmmo / StoredAmmo / ClipSize for each hand holding
// a gun (scaled like the Primary* vars). For a trigger-class secondary (e.g.
// the C4 Detonator), ExplosivesStoredAmmo carries Secondary_TriggerTargets
// (with ExplosivesCurrentAmmo = 0) while per-hand data applies. The script's
// per-hand and secondary VR counters read them
// (assets/scripts/MrxGuiHudAmmoCountersNew.lua).
//
// Calls (original): PoseStore_HandleToSlot, ComponentStore_Find,
// Inventory_PickNextPrimary (thunk, lazily patched native), RelationIter_Begin
// / _Next (+ the inline pool return), Relation_FindRecord, FUN_004d54b0,
// KeyboardLcd_ShowAmmo (lazily patched VM-entry slot, native target; its
// first caller is now ours), lua_checkstack, lua_pushstring,
// LuaStack_PackPairsIntoTable.
// Writes: AmmoState +0x28..+0x44.
#pragma once

#include <cstddef>
#include <cstdint>

#include "game/hud.hpp"

namespace mc2vr::reimpl {

// The publisher as our factory allocates it: the stock object, then the VR
// members (the last published per-hand data).
struct AmmoStateVr {
    game::AmmoState stock;
    struct Hand {
        uint32_t gun;                   // 0 = empty hand (no vars)
        int32_t current, stored, clip;  // scaled like the Primary* vars
        bool operator==(const Hand &) const = default;
    };
    struct PerHand {
        bool applies;  // weapons::hud_hand_guns
        Hand hand[2];  // weapons::kLeftHand, kRightHand
        bool operator==(const PerHand &) const = default;
    };
    uint32_t vr_magic;  // kVrMagic: allocated by our factory
    PerHand hands;
    static constexpr uint32_t kVrMagic = 0x52564d41u;  // 'AMVR'
};
static_assert(offsetof(AmmoStateVr, vr_magic) == 0x48 && sizeof(game::AmmoState) == 0x48);

void *AmmoState_Create();
bool AmmoState_PollChanged(game::AmmoState *self, uint32_t a, uint32_t b);
void AmmoState_PublishVars(game::AmmoState *self, game::LuaState *const *lua, uint32_t b);

} // namespace mc2vr::reimpl
