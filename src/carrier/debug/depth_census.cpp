// debug_depth_census — see depth_census.hpp.

#include "debug/depth_census.hpp"

#include <cstdio>
#include <cstring>

#include "hooks/shader_reimpl.hpp"
#include "log.hpp"
#include "vr/dxvk_interop.hpp"

namespace mc2vr::depth_census {

namespace {

bool g_enabled = false;
SRWLOCK g_lock = SRWLOCK_INIT;  // taps (render thread) against the report (poller thread)

enum class What : uint8_t { RenderState, Clear };

// One distinct (what, surface, values, caller) per window.
struct Entry {
    What what;
    bool reversed;
    IDirect3DSurface9 *surface;
    uint32_t state;     // the render state (RenderState)
    uint32_t a, b;      // logical, physical (RenderState); flags, colour (Clear)
    float z_in, z_out;  // Clear
    uint32_t ret, up;   // the call's return address, the first code address above it
    uint64_t count;
};
constexpr int kMaxEntries = 256;
Entry g_entries[kMaxEntries];
int g_n = 0;
uint64_t g_overflow = 0, g_render_states = 0, g_clears = 0;

// The surfaces seen this window, described at first sight.
struct Surface {
    IDirect3DSurface9 *ptr;
    bool reversed;
    D3DSURFACE_DESC desc;
    uint32_t vk_format;  // 0 = unknown (no interop answer)
};
// Record draws: [view type][screen-space VS][surface: 0 none, 1 standard, 2 reversed][ZENABLE].
constexpr int kViewTypes = 16;
uint64_t g_draws[kViewTypes][2][3][2] = {};

// The screen-space draws that depth-test a reversed surface, by shader pair.
struct ShaderPair {
    uint8_t view_type;
    uint32_t vs_hash, ps_hash;  // FNV-1a of the bytecode (0: none)
    const char *vs_name;        // our registry name, or nullptr (an original)
    const char *ps_name;        // our registry name, or nullptr
    uint64_t count;
};
constexpr int kMaxPairs = 64;
ShaderPair g_pairs[kMaxPairs];
int g_npairs = 0;

// FNV-1a over a shader's bytecode, as tools/shader_hash.py; cached by object.
struct HashCache {
    const void *object;
    uint32_t hash;
};
constexpr int kHashCache = 256;
HashCache g_hashes[kHashCache];
int g_nhashes = 0;

template <typename Shader>
uint32_t bytecode_hash(Shader *s)
{
    if (s == nullptr) return 0;
    for (int i = 0; i < g_nhashes; i++) {
        if (g_hashes[i].object == s) return g_hashes[i].hash;
    }
    UINT size = 0;
    uint32_t h = 0;
    if (SUCCEEDED(s->GetFunction(nullptr, &size)) && size != 0) {
        uint8_t *const code = new uint8_t[size];
        if (SUCCEEDED(s->GetFunction(code, &size))) {
            h = 0x811c9dc5u;
            for (UINT i = 0; i < size; i++) h = (h ^ code[i]) * 0x01000193u;
        }
        delete[] code;
    }
    if (g_nhashes < kHashCache) g_hashes[g_nhashes++] = {s, h};
    return h;
}

constexpr int kMaxSurfaces = 32;
Surface g_surfaces[kMaxSurfaces];
int g_ns = 0;

bool game_code(uint32_t a)
{
    return (a >= 0x00401000u && a < 0x00b05000u) || (a >= 0x01a48000u && a < 0x03772000u);
}

uintptr_t g_self_base = 0, g_self_end = 0;
void init_self_range()
{
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery((const void *)&init_self_range, &mbi, sizeof(mbi)) == 0) return;
    const auto base = (uintptr_t)mbi.AllocationBase;
    const auto *dos = (const IMAGE_DOS_HEADER *)base;
    const auto *nt = (const IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    g_self_base = base;
    g_self_end = base + nt->OptionalHeader.SizeOfImage;
}
bool self_code(uint32_t a)
{
    return a >= g_self_base && a < g_self_end;
}

// The first code address above the arguments other than the return address:
// the caller of the game's Dx9_* wrapper (heuristic, like camera_census).
uint32_t caller_above(uint32_t ret, const uint32_t *stack)
{
    if (g_self_end == 0) init_self_range();
    for (int i = 0; stack != nullptr && i < 32; i++) {
        const uint32_t a = stack[i];
        if (a != ret && (game_code(a) || self_code(a))) return a;
    }
    return 0;
}

void note_surface(IDirect3DSurface9 *s, bool reversed)
{
    if (s == nullptr) return;
    for (int i = 0; i < g_ns; i++) {
        if (g_surfaces[i].ptr == s) return;
    }
    if (g_ns >= kMaxSurfaces) return;
    Surface &out = g_surfaces[g_ns++];
    out = {s, reversed, {}, 0};
    s->GetDesc(&out.desc);
    dxvk::ID3D9VkInteropTexture *vk = nullptr;
    if (SUCCEEDED(s->QueryInterface(dxvk::kIID_InteropTexture, reinterpret_cast<void **>(&vk))) && vk != nullptr) {
        VkImageCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        VkImage image = VK_NULL_HANDLE;
        if (SUCCEEDED(vk->GetVulkanImageInfo(&image, nullptr, &info))) out.vk_format = (uint32_t)info.format;
        vk->Release();
    }
}

void add(const Entry &e)
{
    for (int i = 0; i < g_n; i++) {
        Entry &x = g_entries[i];
        if (x.what == e.what && x.surface == e.surface && x.state == e.state && x.a == e.a && x.b == e.b &&
            std::memcmp(&x.z_in, &e.z_in, 4) == 0 && std::memcmp(&x.z_out, &e.z_out, 4) == 0 && x.ret == e.ret &&
            x.up == e.up) {
            x.count++;
            return;
        }
    }
    if (g_n >= kMaxEntries) {
        g_overflow++;
        return;
    }
    g_entries[g_n] = e;
    g_entries[g_n].count = 1;
    g_n++;
}

const char *compare_name(uint32_t f)
{
    static const char *const names[] = {"?", "NEVER", "LESS", "EQUAL", "LESSEQUAL",
                                        "GREATER", "NOTEQUAL", "GREATEREQUAL", "ALWAYS"};
    return f <= 8 ? names[f] : "?";
}

float bits_float(uint32_t b)
{
    float f;
    std::memcpy(&f, &b, 4);
    return f;
}

void describe(uint32_t a, char *out, size_t size)
{
    if (a == 0) {
        std::snprintf(out, size, "-");
        return;
    }
    describe_code_address(reinterpret_cast<void *>((uintptr_t)a), out, size);
}

} // namespace

bool set_enabled(const char *value)
{
    if (std::strcmp(value, "on") == 0) g_enabled = true;
    else if (std::strcmp(value, "off") == 0) g_enabled = false;
    else return false;
    if (g_enabled) MC2VR_LOG("depth census: on (debug_depth_census)");
    return true;
}

bool enabled()
{
    return g_enabled;
}

void on_render_state(IDirect3DSurface9 *surface, bool reversed, D3DRENDERSTATETYPE state, DWORD logical,
                     DWORD physical, uintptr_t ret, const uint32_t *stack)
{
    if (!g_enabled) return;
    AcquireSRWLockExclusive(&g_lock);
    g_render_states++;
    note_surface(surface, reversed);
    add({What::RenderState, reversed, surface, (uint32_t)state, logical, physical, 0.0f, 0.0f, (uint32_t)ret,
         caller_above((uint32_t)ret, stack), 0});
    ReleaseSRWLockExclusive(&g_lock);
}

void on_draw(uint8_t view_type, bool surface_reversed, bool no_surface, bool zenable, bool screen_space,
             IDirect3DVertexShader9 *vs)
{
    if (!g_enabled) return;
    const int vt = view_type < kViewTypes ? view_type : kViewTypes - 1;
    const int s = no_surface ? 0 : (surface_reversed ? 2 : 1);
    AcquireSRWLockExclusive(&g_lock);
    g_draws[vt][screen_space ? 1 : 0][s][zenable ? 1 : 0]++;
    if (screen_space && surface_reversed && zenable) {
        IDirect3DDevice9 *dev = nullptr;
        IDirect3DPixelShader9 *ps = nullptr;
        if (vs != nullptr && SUCCEEDED(vs->GetDevice(&dev)) && dev != nullptr) {
            dev->GetPixelShader(&ps);
            dev->Release();
        }
        const uint32_t vh = bytecode_hash(vs), ph = bytecode_hash(ps);
        const char *const name = ps != nullptr ? hooks::shader_reimpl::name_of(ps) : nullptr;
        if (ps != nullptr) ps->Release();
        int i = 0;
        for (; i < g_npairs; i++) {
            const ShaderPair &p = g_pairs[i];
            if (p.view_type == view_type && p.vs_hash == vh && p.ps_hash == ph) break;
        }
        if (i < g_npairs) g_pairs[i].count++;
        else if (g_npairs < kMaxPairs) {
            g_pairs[g_npairs++] = {view_type, vh, ph, vs != nullptr ? hooks::shader_reimpl::name_of(vs) : nullptr, name, 1};
        }
    }
    ReleaseSRWLockExclusive(&g_lock);
}

void on_clear(IDirect3DSurface9 *surface, bool reversed, DWORD flags, D3DCOLOR color, float z_in, float z_out,
              uintptr_t ret, const uint32_t *stack)
{
    if (!g_enabled) return;
    AcquireSRWLockExclusive(&g_lock);
    g_clears++;
    note_surface(surface, reversed);
    add({What::Clear, reversed, surface, 0, flags, color, z_in, z_out, (uint32_t)ret,
         caller_above((uint32_t)ret, stack), 0});
    ReleaseSRWLockExclusive(&g_lock);
}

void report_window()
{
    if (!g_enabled) return;
    static Entry entries[kMaxEntries];
    static Surface surfaces[kMaxSurfaces];
    static uint64_t draws[kViewTypes][2][3][2];
    static ShaderPair pairs[kMaxPairs];
    AcquireSRWLockExclusive(&g_lock);
    const int npairs = g_npairs;
    std::memcpy(pairs, g_pairs, npairs * sizeof(ShaderPair));
    g_npairs = 0;
    std::memcpy(draws, g_draws, sizeof draws);
    std::memset(g_draws, 0, sizeof g_draws);
    const int n = g_n, ns = g_ns;
    std::memcpy(entries, g_entries, n * sizeof(Entry));
    std::memcpy(surfaces, g_surfaces, ns * sizeof(Surface));
    const uint64_t overflow = g_overflow, rs = g_render_states, clears = g_clears;
    g_n = g_ns = 0;
    g_overflow = g_render_states = g_clears = 0;
    ReleaseSRWLockExclusive(&g_lock);

    MC2VR_LOG("depth census: window: renderStates=%llu clears=%llu entries=%d surfaces=%d overflow=%llu",
              (unsigned long long)rs, (unsigned long long)clears, n, ns, (unsigned long long)overflow);
    static const char *const kSurface[3] = {"none", "standard", "reversed"};
    for (int vt = 0; vt < kViewTypes; vt++) {
        for (int m = 0; m < 2; m++) {
            for (int s = 0; s < 3; s++) {
                for (int z = 0; z < 2; z++) {
                    if (draws[vt][m][s][z] == 0) continue;
                    MC2VR_LOG("depth census: draws view type %d: VS depth %s, depth %s, ZENABLE %s x%llu", vt,
                              m ? "screen-space" : "camera", kSurface[s], z ? "on" : "off",
                              (unsigned long long)draws[vt][m][s][z]);
                }
            }
        }
    }
    for (int i = 0; i < npairs; i++) {
        const ShaderPair &p = pairs[i];
        MC2VR_LOG("depth census: screen-space draws on a reversed surface, view type %u: VS %08x (%s) PS %08x (%s) "
                  "x%llu",
                  (unsigned)p.view_type, (unsigned)p.vs_hash, p.vs_name ? p.vs_name : "original",
                  (unsigned)p.ps_hash, p.ps_name ? p.ps_name : "original", (unsigned long long)p.count);
    }
    for (int i = 0; i < ns; i++) {
        const Surface &s = surfaces[i];
        MC2VR_LOG("depth census: surface %p %s: D3D format %u %ux%u ms=%u -> VkFormat %u", (void *)s.ptr,
                  s.reversed ? "reversed" : "standard", (unsigned)s.desc.Format, s.desc.Width, s.desc.Height,
                  (unsigned)s.desc.MultiSampleType, s.vk_format);
    }
    for (int i = 0; i < n; i++) {
        const Entry &e = entries[i];
        char ret[96], up[96], values[128];
        describe(e.ret, ret, sizeof ret);
        describe(e.up, up, sizeof up);
        if (e.what == What::Clear) {
            std::snprintf(values, sizeof values, "Clear flags=%s%s%s colour=0x%08x z %g -> %g",
                          (e.a & D3DCLEAR_TARGET) ? "T" : "", (e.a & D3DCLEAR_ZBUFFER) ? "Z" : "",
                          (e.a & D3DCLEAR_STENCIL) ? "S" : "", (unsigned)e.b, e.z_in, e.z_out);
        } else if (e.state == D3DRS_ZFUNC) {
            std::snprintf(values, sizeof values, "ZFUNC %s -> %s", compare_name(e.a), compare_name(e.b));
        } else {
            std::snprintf(values, sizeof values, "%s 0x%08x (%g) -> 0x%08x (%g)",
                          e.state == D3DRS_DEPTHBIAS ? "DEPTHBIAS" : "SLOPESCALEDEPTHBIAS", (unsigned)e.a,
                          bits_float(e.a), (unsigned)e.b, bits_float(e.b));
        }
        MC2VR_LOG("depth census: %s on %p (%s) x%llu | caller=%s <- %s", values, (void *)e.surface,
                  e.surface == nullptr ? "none" : (e.reversed ? "reversed" : "standard"),
                  (unsigned long long)e.count, ret, up);
    }
}

} // namespace mc2vr::depth_census
