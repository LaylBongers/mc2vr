// The engine's texture record, as the sampler binds read it. Layout: Ghidra
// /RenderPath/TextureView; producers and the RE trail on its comment and in
// docs/reverse_engineering/texture_filtering.md.
#pragma once

#include <d3d9.h>

#include <cstddef>
#include <cstdint>

#include "game/function.hpp"

namespace mc2vr::game {

// TextureView.samplerFlags bits (read by RenderShell_ApplyViewSamplerStates).
// 0x10 / 0x20 / 0x80 are set by some asset files; no reader found.
enum : uint16_t {
    kTexFlagPoint = 0x01,     // MIN/MAG POINT, MIP NONE
    kTexFlagClampU = 0x02,    // else WRAP
    kTexFlagClampV = 0x04,
    kTexFlagClampW = 0x08,
    kTexFlagMipPoint = 0x40,  // MIP POINT instead of LINEAR
};

// TextureView.type.
enum : uint8_t {
    kTexTypeCpu = 0,           // created at runtime, single level (constructor default)
    kTexType2DAsset = 1,       // loaded from a texture file
    kTexTypeCubeAsset = 2,
    kTexTypeRenderTarget = 4,  // render targets (D3DUSAGE_RENDERTARGET, live-confirmed);
                               // levels/residentLevels/format are stale on these
};

// 0x34 bytes; embedded at +0x1c of g_TextureRegistry entries, standalone for
// render-target records (bloom, ColorBufferCopy, ...).
struct TextureView {
    void *vftable;                   // +0x00 stub vtable 0x00bd4c60
    uint16_t width;                  // +0x04 0xffff for render targets
    uint16_t height;                 // +0x06
    uint16_t depth;                  // +0x08
    uint16_t levels;                 // +0x0a mip levels in the file / as created
    uint16_t residentLevels;         // +0x0c levels actually loaded (streaming quality)
    uint16_t pad_0e;
    IDirect3DBaseTexture9 *texture;  // +0x10
    IDirect3DBaseTexture9 *prevTexture;  // +0x14 kept during stream-in
    uint32_t byteSize;               // +0x18
    uint32_t prevByteSize;           // +0x1c
    uint32_t mipLodBias;             // +0x20 float bits, passed to the device as is
    D3DFORMAT format;                // +0x24
    uint16_t samplerFlags;           // +0x28 kTexFlag*
    uint8_t type;                    // +0x2a kTexType*
    uint8_t pad_2b;
    uint16_t qualityMipMask[4];      // +0x2c per streaming quality level
};
static_assert(offsetof(TextureView, levels) == 0x0a);
static_assert(offsetof(TextureView, residentLevels) == 0x0c);
static_assert(offsetof(TextureView, texture) == 0x10);
static_assert(offsetof(TextureView, mipLodBias) == 0x20);
static_assert(offsetof(TextureView, samplerFlags) == 0x28);
static_assert(offsetof(TextureView, type) == 0x2a);
static_assert(sizeof(TextureView) == 0x34);

// A g_TextureRegistry entry (HashTable_FindByHash64's result): the fields
// PgPrimitive_SubmitToGPU's named-texture binds and the runtime texture
// producers (ResourceRegistry_FindOrCreateResident's users) touch.
struct TextureRegistryEntry {
    uint8_t x00[0x14];
    uint16_t kind;                   // +0x14 state: 2 loaded, 3 missing, 4 resident; 2 and 4 are bound
    uint16_t stateFlags;             // +0x16 low bits = 4 for resident entries
    uint8_t dynamic;                 // +0x18 runtime producers set 1
    uint8_t x19[0x1c - 0x19];
    TextureView view;                // +0x1c
    uint16_t dynamicIndex;           // +0x50 DynamicTextureTable_Add's index
};
static_assert(offsetof(TextureRegistryEntry, kind) == 0x14 && offsetof(TextureRegistryEntry, view) == 0x1c);
static_assert(offsetof(TextureRegistryEntry, dynamic) == 0x18 && offsetof(TextureRegistryEntry, dynamicIndex) == 0x50);
static_assert(offsetof(TextureRegistryEntry, view) + offsetof(TextureView, texture) == 0x2c);
static_assert(offsetof(TextureRegistryEntry, view) + offsetof(TextureView, samplerFlags) == 0x44);

// Registry key type tag of textures: the key is {u32 name hash (Lti_LazyNameHash), u32 tag},
// as one little-endian u64 (tag high).
inline constexpr uint32_t kTextureTypeTag = 0xf011157au;
inline constexpr uint64_t texture_key(uint32_t name_hash) { return ((uint64_t)kTextureTypeTag << 32) | name_hash; }

// Reference classes of TextureRegistry_FindOrCreateAddRef (Resource_AddRef's four counts).
inline constexpr uint32_t kTextureRefClassShell = 3;  // the render shell's own targets and GUI textures

// The registry's lock (g_TextureRegistryLock, render_shell.hpp: texture_registry_lock()) is
// taken by FindOrCreateResident itself; FindOrCreateAddRef expects the caller to hold it.
// Find-or-create by key and force the entry resident (state 4: never streamed from a
// package). EAX = registry (g_TextureRegistry), stack = &key; ret 4.
inline constexpr Function<TextureRegistryEntry *(void *registry, const uint64_t *key)>
    ResourceRegistry_FindOrCreateResident{"ResourceRegistry_FindOrCreateResident", 0x00873360u, {EAX, STK}};
// Find-or-create by key and add a reference of class `ref_class`. EAX = registry; ret 8.
inline constexpr Function<TextureRegistryEntry *(void *registry, const uint64_t *key, uint32_t ref_class)>
    TextureRegistry_FindOrCreateAddRef{"TextureRegistry_FindOrCreateAddRef", 0x00874140u, {EAX, STK, STK}};
// Lists a runtime-made entry (the per-frame deferred release of view.prevTexture walks the
// list); returns its index in AX (the producers store it at +0x50). Caller pops.
inline constexpr Function<uint32_t(TextureRegistryEntry *entry)> DynamicTextureTable_Add{"DynamicTextureTable_Add",
                                                                                          0x0085c260u, {STK}};

} // namespace mc2vr::game
