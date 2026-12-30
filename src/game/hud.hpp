// The game's HUD drawing called from RenderShell_EndSubView
// (docs/reverse_engineering/gui_renderer.md; Ghidra plates). These emit
// ordinary draw records during the scene build.
#pragma once

#include <cstddef>
#include <cstdint>

#include "game/function.hpp"
#include "game/global.hpp"
#include "game/lua.hpp"

namespace mc2vr::game {

using DAT_01174cdc = Global<uint8_t *, 0x01174cdcu>;  // +0x63 u8: the HUD draws this frame
// The GUI manager (docs/reverse_engineering/gui_widgets.md): +0x60 screen info,
// +0x68 widget table, +0x6c the world-marker / HUD context; the GUI's ESI input.
using g_GuiMgr = Global<uint8_t *, 0x01174fb0u>;
constexpr uintptr_t kHudEnabledFlag = 0x63;
constexpr uintptr_t kHudContext = 0x6c;

// The depth-tested world icons (vehicle entry, pickups, objectives).
inline constexpr Function<void(void *ctx, uint32_t view)> Hud_DrawWorldMarkers{"Hud_DrawWorldMarkers", 0x0060f610u,
                                                                               {STK, STK}};
// Off-screen / objective indicators (RenderShell_EndSubView step 4,
// 0x0060fe20..0x006105dd, stdcall ret 8). Reimplemented:
// reimpl/hud/offscreen_indicators.hpp.
inline constexpr Function<void(void *ctx, uint32_t view)> Hud_DrawOffscreenIndicators{
    "Hud_DrawOffscreenIndicators", 0x0060fe20u, {STK, STK}, Pops{8}};
inline constexpr Function<void(uint32_t view)> Bink_DrawOverlays{"Bink_DrawOverlays", 0x00709890u, {STK}};
// The GUI (-> mrxgui manager -> Scaleform).
inline constexpr Function<void(uint8_t *esi, uint32_t view)> GuiMgr_DrawView{"GuiMgr_DrawView", 0x00609d80u, {ESI, STK}};

// ---- off-screen / objective indicators (Hud_DrawOffscreenIndicators 0x0060fe20,
// Hud_IndicatorNdcToPixels 0x00612800) ----

// One double-buffered off-screen indicator entry (0x68 bytes); paired in
// OffscreenIndicatorSlot (0xd0 stride) starting at ctx + 0x3020.
struct OffscreenIndicator {
    float worldPos[3];      // +0x00
    uint32_t x0c;           // +0x0c (read by Hud_IndicatorNdcToPixels, unused)
    float quat[4];          // +0x10 OBB orientation
    float color[3];         // +0x20 RGB (alpha computed from distance fade)
    float pulseColor[3];    // +0x2c RGB for pulse ring (flag bit 0)
    float halfSize;         // +0x38 base half-size in 640x480 design units
    float fadeInnerDist;    // +0x3c distance where alpha starts fading from 1
    float fadeOuterDist;    // +0x40 distance where alpha reaches 0
    float clampRadiusSq;    // +0x44 > 0: clamp Y to screen edge when XZ dist^2 <= this
    uint32_t iconTexHash;   // +0x48 main icon texture hash
    float aabb[6];          // +0x4c local OBB min[3], max[3] (flag bit 1)
    uint32_t flags;         // +0x64 bit 0 pulse ring, bit 1 OBB corner brackets, bit 2 2D XZ fade dist
};
static_assert(offsetof(OffscreenIndicator, quat) == 0x10 && offsetof(OffscreenIndicator, color) == 0x20 &&
              offsetof(OffscreenIndicator, pulseColor) == 0x2c && offsetof(OffscreenIndicator, halfSize) == 0x38 &&
              offsetof(OffscreenIndicator, fadeInnerDist) == 0x3c &&
              offsetof(OffscreenIndicator, fadeOuterDist) == 0x40 &&
              offsetof(OffscreenIndicator, clampRadiusSq) == 0x44 &&
              offsetof(OffscreenIndicator, iconTexHash) == 0x48 && offsetof(OffscreenIndicator, aabb) == 0x4c &&
              offsetof(OffscreenIndicator, flags) == 0x64 && sizeof(OffscreenIndicator) == 0x68);

struct OffscreenIndicatorSlot {
    OffscreenIndicator buf[2];
};
static_assert(sizeof(OffscreenIndicatorSlot) == 0xd0);

// Partial layout of the HUD context ([g_GuiMgr + 0x6c]) as read by
// Hud_DrawOffscreenIndicators.
struct HudOffscreenContext {
    uint8_t x00[4];
    uint8_t activeBuf;                 // +0x04 write buffer (0/1); reader uses 1 - activeBuf
    uint8_t x05[0x10 - 0x05];
    uint32_t counts[2];                // +0x10 entry count per buffer
    uint8_t x18[0x3020 - 0x18];
    uint8_t slotsBytes[0xce70 - 0x3020];  // +0x3020 OffscreenIndicatorSlot[]
    float pulsePhase;                  // +0xce70 [0, 1] pulse/bob phase
    const OffscreenIndicator &indicator(uint32_t index, uint32_t buf) const
    {
        return reinterpret_cast<const OffscreenIndicatorSlot *>(slotsBytes)[index].buf[buf];
    }
};
static_assert(offsetof(HudOffscreenContext, activeBuf) == 0x04 && offsetof(HudOffscreenContext, counts) == 0x10 &&
              offsetof(HudOffscreenContext, slotsBytes) == 0x3020 &&
              offsetof(HudOffscreenContext, pulsePhase) == 0xce70);

// Projects an indicator's 3D OBB into screen space and draws its 4 corner
// L-brackets (0x00612800..0x0061312e): EAX = indicator, EDX = view, stack =
// (scaleX, scaleY, rgba*, aabb[6]), ret 0x24. Reimplemented:
// reimpl/hud/offscreen_indicators.hpp.
inline constexpr Function<void(const OffscreenIndicator *ind, uint32_t view, float scaleX, float scaleY,
                               const float *rgba, float minX, float minY, float minZ, float maxX, float maxY,
                               float maxZ)>
    Hud_IndicatorNdcToPixels{"Hud_IndicatorNdcToPixels",
                             0x00612800u,
                             {EAX, EDX, STK, STK, STK, STK, STK, STK, STK, STK, STK},
                             Pops{0x24}};

// Draws a textured screen-space quad (0x006178c0..0x00617c66, startup-patched
// slot 0x024d2a54 -> gate 0x00412d97 `sub esp,0x154; jmp 0x006178cc`):
// EAX = rgba[4], XMM2 = u0, 12 stack args (screenInfo, x0, y0, x1, y1,
// texHash, v0, u1, v1, rotation, aspect, z), ret 0x30.
inline constexpr Function<void(const float *rgba, float u0, void *screenInfo, float x0, float y0, float x1, float y1,
                               uint32_t texHash, float v0, float u1, float v1, float rotation, float aspect, float z)>
    Gui_DrawTexturedRect{"Gui_DrawTexturedRect",
                         0x006178c0u,
                         {EAX, XMM2, STK, STK, STK, STK, STK, STK, STK, STK, STK, STK, STK, STK},
                         Pops{0x30}};

// Pulse-ring texture hash used by Hud_DrawOffscreenIndicators (flag bit 0).
using g_OffscreenPulseTexHash = Global<uint32_t, 0x00ed9fa4u>;

// ---- the reticle state (Ghidra plates: ReticleState_Create, HudWeapons_PollChanged,
// Reticle_UpdateState; docs/reverse_engineering/gui_scripts.md) ----

// The HUD's weapon tracker behind the reticle: 0x40 bytes from the factory
// ReticleState_Create (0x005f04f0), vtable 0x00bbb320 (+8 HudWeapons_PollChanged,
// +0xc Reticle_UpdateState, +0x10 the deleting destructor).
struct ReticleState {
    uint8_t x00[0x20];
    uint32_t x20;        // +0x20 key into the relation 0x00df8b90 (Reticle_UpdateState's lock-on radius; role unknown)
    uint32_t owner;      // +0x24 the human whose weapons the HUD shows
    uint32_t current;    // +0x28 the current gun
    uint32_t holstered;  // +0x2c
    uint32_t secondary;  // +0x30 the explosives category
    uint8_t x34[4];
    uint8_t dirty;       // +0x38 bit 0 current, 1 holstered, 2 secondary changed (Reticle_UpdateState publishes)
    uint8_t x39[0x40 - 0x39];
};
static_assert(offsetof(ReticleState, owner) == 0x24 && offsetof(ReticleState, dirty) == 0x38 &&
              sizeof(ReticleState) == 0x40);
inline constexpr uint8_t kReticleDirtyCurrent = 1, kReticleDirtyHolstered = 2, kReticleDirtySecondary = 4;

// HudWeapons_PollChanged (0x005f0080..0x005f01a1, vtable slot +8): thiscall
// (ECX = state; two stack words, unread), ret 8 -> AL: any dirty bit set.
// Reimplemented (reimpl/hud/hud_weapons_poll.hpp).
inline constexpr Function<bool(ReticleState *self, uint32_t a, uint32_t b)> HudWeapons_PollChanged{
    "HudWeapons_PollChanged", 0x005f0080u, {ECX, STK, STK}, Pops{8}};
// The table HudWeapons_PollChanged looks the owner up in (PoseStore_HandleToSlot's
// ESI) and its row arrays: an owner whose row is set shows inventory +8 as its
// current gun (role unknown; the ride table at 0x00df8160 has the same shape).
inline constexpr uintptr_t g_Table_00df7458 = 0x00df7458u;
using g_Table_00df744c = Global<const uint32_t *, 0x00df744cu>;
using g_Table_00df746c = Global<const int32_t *, 0x00df746cu>;

// Reticle_UpdateState (0x005f01b0..0x005f04e5, vtable slot +0xc): thiscall
// (ECX = state; stack = the event's &L, an unread word), ret 8. Publishes the
// dirty parts as the GuiWeaponEquippedUpdate vars. Reimplemented
// (reimpl/hud/reticle_state.hpp).
inline constexpr Function<void(ReticleState *self, LuaState *const *lua, uint32_t b)> Reticle_UpdateState{
    "Reticle_UpdateState", 0x005f01b0u, {ECX, STK, STK}, Pops{8}};
// Its data: the gun's weapon-UI record (+0 the icon texture = uNewCurrentGun,
// +4 uReticleTexture, +8 health type (1 straight), +0xc reticle type (1
// Homing, 3 Laser, 4 None), +0x14 u8 crosshair), the lock-on record (+0 type,
// 3 = none; +8 float max lock-on angle, degrees), the relation keyed by
// ReticleState +0x20, the degrees-to-radians constant (a .data global).
inline constexpr uintptr_t g_Store_WeaponUi = 0x017bba48u;
inline constexpr uintptr_t g_Store_WeaponLockOn = 0x017bd618u;
inline constexpr uintptr_t g_Rel_00df8b90 = 0x00df8b90u;
using g_DegToRad = Global<float, 0x00df57d8u>;
// tan(x) from the sine table (cdecl(x) -> XMM0).
inline constexpr Function<float(float x)> Float_TanTable{"Float_TanTable", 0x00491110u, {STK}, RET_XMM0};
// Builds the projection matrix of a view (ESI = out 4x4, 16-aligned; cdecl ctx
// = the render shell's view block, shell + 0xe90 for view 1).
inline constexpr Function<void(float *out, const uint8_t *view)> Camera_BuildProjection{
    "Camera_BuildProjection", 0x005efd30u, {ESI, STK}};
// The d3dx9 import thunk (jmp [0x00b05634]): stdcall(out, v, m).
inline constexpr Function<float *(float *out, const float *v, const float *m)> D3DXVec4Transform{
    "D3DXVec4Transform", 0x0096bda0u, {STK, STK, STK}};

// ---- the script event publishers (static 2026-12-24) ----
// The script-event registry 0x00d11270 rows {name, factory, free-list bucket}
// (GuiAmmoUpdate -> AmmoState_Create, GuiWeaponEquippedUpdate ->
// ReticleState_Create). One publisher per script event subscription:
// LuaEvent_Create / LuaEvent_CreatePersistent (0x005f6990 / 0x005f69a0) ->
// FUN_005f6600 -> FUN_005eb420, which reuses one of the same event from the
// bucket's free list (mgr +0x4c[bucket], matched by +0x1a = the row index)
// or calls the row's factory (`call edx`), then slot +0 (init from the Lua
// args: +0x20 the key, +0x24 the owner; nothing else reset). Every handler
// that subscribes gets its own instance (~36 GuiWeaponEquippedUpdate ones in
// gameplay), each polled and published for its handler; each caches what it
// last published in its own fields.
// Allocation: cdecl(size, flags) with EAX = alignment (0: the heap's), ECX =
// heap; freed by pointer (Mem_Free, ESI; finds the heap/pool from the
// pointer, no size), from the shared publisher destructor 0x005ee960 (vtable +0x10).
inline constexpr Function<void *(uint32_t align, uint32_t heap, uint32_t size, uint32_t flags)> Mem_Alloc{
    "Mem_Alloc", 0x0084ae70u, {EAX, ECX, STK, STK}};
inline constexpr uintptr_t kVtbl_ReticleState = 0x00bbb320u;
inline constexpr uintptr_t kVtbl_AmmoState = 0x00bbb294u;
// The publisher base fields the factories set (the rest is left as allocated).
namespace event_publisher {
inline constexpr uintptr_t kVtbl = 0x00, kX0c = 0x0c, kX18 = 0x18, kX08 = 0x08;
}
// Factories (cdecl, no arguments -> the object or null): 0x40 / 0x48 bytes
// from Mem_Alloc(0, 0, size, 1); +0xc = 0, u16 +0x18 = 0, vtable, +8 = 7.
// Reimplemented (reimpl/hud/reticle_state.hpp, ammo_state.hpp).
inline constexpr Function<void *()> ReticleState_Create{"ReticleState_Create", 0x005f04f0u};
inline constexpr Function<void *()> AmmoState_Create{"AmmoState_Create", 0x005ee980u};

// ---- the GUI event var table (static 2026-12-24; Reticle_UpdateState's) ----
// A table under construction in the publisher's frame. GuiVarTable_Begin
// creates it on the event's Lua stack, each setter pushes the key and value
// and GuiVarTable_Store sets them, GuiVarTable_End closes it. Every setter is
// native: the number setter plaintext (one call gate), the bool and string
// setters SecuROM-relocated native code (slots 0x024db48c / 0x024dc750, file
// value = runtime value), the light-userdata setter a lazily patched VM-entry
// slot (0x024d72c0: file VM stub 0x02565d00 -> native 0x024fb830; transcribed
// in reimpl/hud/reticle_state.cpp rather than first-called from our code).
struct GuiVarTable {
    uint8_t active;  // +0 set by Begin
    uint8_t pad1[3];
    int32_t count;   // +4 entries set (End: only when > 0)
    LuaState *L;     // +8
};
static_assert(sizeof(GuiVarTable) == 0xc && offsetof(GuiVarTable, L) == 8);
// ECX = the event's &L, EAX = 3, stdcall(table, 3), ret 8 (the original's
// arguments; their meaning not traced). Thunk, slot patched at startup to
// native 0x00634200.
inline constexpr Function<void(LuaState *const *lua, int a, GuiVarTable *t, int b)> GuiVarTable_Begin{
    "GuiVarTable_Begin", 0x00515030u, {ECX, EAX, STK, STK}, Pops{8}};
// stdcall(table), ret 4: sets the pushed key/value pair. Thunk, slot patched
// at startup to native 0x024ebd90.
inline constexpr Function<void(GuiVarTable *t)> GuiVarTable_Store{"GuiVarTable_Store", 0x0059df30u, {STK}, Pops{4}};
// ESI = &table.count, EAX = &table.L; plain ret.
inline constexpr Function<bool(int32_t *count, LuaState **L)> GuiVarTable_End{"GuiVarTable_End", 0x0059dbd0u, {ESI, EAX}};
// EDI = table, stdcall(key, value), ret 8.
inline constexpr Function<bool(GuiVarTable *t, const char *key, float value)> GuiVarTable_SetNumber{
    "GuiVarTable_SetNumber", 0x0059f350u, {EDI, STK, STK}, Pops{8}};
inline constexpr Function<bool(GuiVarTable *t, const char *key, uint32_t value)> GuiVarTable_SetBool{
    "GuiVarTable_SetBool", 0x0059f2f0u, {EDI, STK, STK}, Pops{8}};
// stdcall(table, key), EDI = value, ret 8.
inline constexpr Function<bool(GuiVarTable *t, const char *key, const char *value)> GuiVarTable_SetString{
    "GuiVarTable_SetString", 0x0059f410u, {STK, STK, EDI}, Pops{8}};

// ---- the ammo state (Ghidra plates: AmmoState_Create, AmmoState_PollChanged,
// AmmoState_PublishVars) ----

// The GuiAmmoUpdate publisher: 0x48 bytes from the factory AmmoState_Create
// (0x005ee980), vtable 0x00bbb294 (+8 AmmoState_PollChanged, +0xc
// AmmoState_PublishVars). The primary values are stored scaled by +0x44.
struct AmmoState {
    uint8_t x00[0x24];
    uint32_t owner;              // +0x24 the human whose ammo the HUD shows
    int32_t primary_current;     // +0x28 PrimaryCurrentAmmo (x scale)
    int32_t primary_stored;      // +0x2c PrimaryStoredAmmo (x scale)
    int32_t primary_clip_size;   // +0x30 PrimaryClipSize (x scale)
    int32_t holstered_current;   // +0x34 HolsteredPrimaryCurrentAmmo
    int32_t holstered_stored;    // +0x38 HolsteredPrimaryStoredAmmo
    int32_t explosives_current;  // +0x3c ExplosivesCurrentAmmo (nil when < 0)
    int32_t explosives_stored;   // +0x40 ExplosivesStoredAmmo (nil when < 0)
    int32_t ammo_scale;          // +0x44 the primary's WeaponProjectileBase +0x26 (1 without)
};
static_assert(offsetof(AmmoState, owner) == 0x24 && offsetof(AmmoState, ammo_scale) == 0x44 && sizeof(AmmoState) == 0x48);

// AmmoState_PollChanged (0x005ee1a0..0x005ee702): thiscall (ECX = state; two
// unread stack words), ret 8 -> AL: the values changed (then stored).
// Reimplemented (reimpl/hud/ammo_state.hpp).
inline constexpr Function<bool(AmmoState *self, uint32_t a, uint32_t b)> AmmoState_PollChanged{
    "AmmoState_PollChanged", 0x005ee1a0u, {ECX, STK, STK}, Pops{8}};
// AmmoState_PublishVars (0x005ee710..0x005ee95f): thiscall (ECX = state; stack
// = the event's &L, an unread word), ret 8. Reimplemented (ammo_state.hpp).
inline constexpr Function<void(AmmoState *self, LuaState *const *lua, uint32_t b)> AmmoState_PublishVars{
    "AmmoState_PublishVars", 0x005ee710u, {ECX, STK, STK}, Pops{8}};
// Its callees and data. The Logitech keyboard LCD applet (KeyboardLcd_Init;
// object behind the global 0x00ed2b14, set by GameState3_Update), told each
// poll about the primary (slot 0) and the explosive (slot 1) for its ammo
// readout; returns at once without such a keyboard: ESI = the LCD object,
// EAX = slot, stdcall(gun, current, clip size, stored), ret 0x10. Lazily patched VM-entry slot
// 0x024d7a50 (file VM stub 0x0256ca30 -> native 0x02504ff0); AmmoState_PollChanged
// is its only caller.
inline constexpr Function<void(void *observer, uint32_t slot, uint32_t gun, int32_t current, int32_t clip,
                               int32_t stored)>
    KeyboardLcd_ShowAmmo{"KeyboardLcd_ShowAmmo", 0x004f6ad0u, {ESI, EAX, STK, STK, STK, STK}, Pops{0x10}};
using g_KeyboardLcd = Global<void *, 0x00ed2b14u>;
// The sub-weapon chain relation the vehicle path walks (Relation_FindRecord;
// a record's +4 = the next key).
inline constexpr uintptr_t g_Rel_00df6e08 = 0x00df6e08u;
// lua_pushstring(L, s): ESI = L, cdecl s (null: nil).
inline constexpr Function<void(LuaState *L, const char *s)> lua_pushstring{"lua_pushstring", 0x0085dc10u, {ESI, STK}};
// Replaces the key/value pairs on the stack (count, -1: all above base) with
// one table holding them (lua_createtable, lua_insert, lua_settable):
// stdcall(&L, count), ret 8.
inline constexpr Function<void(LuaState *const *lua, int count)> LuaStack_PackPairsIntoTable{
    "LuaStack_PackPairsIntoTable", 0x005a12e0u, {STK, STK}, Pops{8}};

// Hud_DrawQuad (0x00617c70..0x00617db7): draws a screen-space world-marker or
// pinned-marker quad. EAX = drawCtx ([[g_GuiMgr]+0x60]), XMM5 = cx, XMM6 = cy,
// XMM1 = size, stack = (depth, rgba, texHash, xScale, yScale), ret 0x14.
// Reimplemented: reimpl/hud/draw_quad.hpp.
inline constexpr Function<void(const void *drawCtx, float cx, float cy, float size, float depth, const float *rgba,
                               uint32_t texHash, float xScale, float yScale)>
    Hud_DrawQuad{"Hud_DrawQuad", 0x00617c70u, {EAX, XMM5, XMM6, XMM1, STK, STK, STK, STK, STK}, Pops{0x14}};

} // namespace mc2vr::game
