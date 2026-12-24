// Reversed-Z at the device — see reversed_z.hpp.

#include "vr/reversed_z.hpp"

#include <cstdio>
#include <cstring>

#include "debug/depth_census.hpp"
#include "game/render_shell.hpp"
#include "log.hpp"
#include "vr/dxvk_interop.hpp"
#include "vr/gui_layer_targets.hpp"
#include "vr/hud.hpp"
#include "vr/reversed_z_math.hpp"
#include "vr/shader_constants.hpp"

namespace mc2vr::reversed_z {

namespace {

enum class DepthKind : uint8_t { None, Standard, Reversed };

// Where a vertex shader's depth comes from.
enum class VsKind : uint8_t {
    None,          // no vertex shader (fixed function)
    Camera,        // the view's projection: viewContextData, LocalToProj, g_ViewProjMtx
    ScreenOurs,    // one of our screen-space vertex shaders (the depth flag)
    ScreenOriginal // an original without the view's camera: literal stock depths, unflipped
};

// The depth state the game set (the stock sense), D3D9's defaults until set.
struct LogicalDepthState {
    DWORD zfunc = D3DCMP_LESSEQUAL;
    DWORD depthBias = 0;       // float bits
    DWORD slopeScaleBias = 0;  // float bits
};

IDirect3DDevice9 *g_device = nullptr;
DeviceServices g_svc{};
LogicalDepthState g_logical;
DWORD g_zenable = D3DZB_TRUE;                // passed through; tracked for the draw counters
IDirect3DSurface9 *g_bound = nullptr;        // the physical depth surface on the device
DepthKind g_bound_kind = DepthKind::None;
bool g_mapping_reversed = false;             // the last surface bound is reversed (none keeps it)
IDirect3DVertexShader9 *g_vs = nullptr;      // the bound vertex shader
VsKind g_vs_kind = VsKind::None;
bool g_flag_valid = false;                   // c255 holds the flag as last uploaded ...
bool g_flag_value = false;                   // ... with this value

// Window counters (main thread; the report reads them from the poller).
constexpr uint32_t kViewTypes = 16;
uint64_t g_remapped = 0, g_bias_flipped = 0, g_clears_flipped = 0, g_reissues = 0, g_flag_uploads = 0,
         g_misses = 0;
uint64_t g_binds[3] = {};  // by DepthKind
// Record draws by view type that depth-test a reversed surface: with the
// view's projection, with our screen-space vertex shaders (flipped), and the
// misses (an original screen-space or no vertex shader: unflipped literals).
uint64_t g_draws_camera[kViewTypes] = {}, g_draws_screen[kViewTypes] = {}, g_draws_missed[kViewTypes] = {};
uint64_t g_misses_total = 0;
constexpr uint64_t kMissLogs = 8;  // the first misses of the run are logged

DepthKind classify(IDirect3DSurface9 *s)
{
    if (s == nullptr) return DepthKind::None;
    return is_reversed_surface(s) ? DepthKind::Reversed : DepthKind::Standard;
}

VsKind classify(IDirect3DVertexShader9 *vs)
{
    if (vs == nullptr) return VsKind::None;
    if (g_svc.is_screen_space_vs != nullptr && g_svc.is_screen_space_vs(vs)) return VsKind::ScreenOurs;
    const shader_constants::Table *const t = shader_constants::of(vs);
    if (t != nullptr && (t->find("viewContextData") != nullptr || t->find("LocalToProj") != nullptr ||
                         t->find("g_ViewProjMtx") != nullptr)) {
        return VsKind::Camera;
    }
    return VsKind::ScreenOriginal;
}

DWORD physical_of(D3DRENDERSTATETYPE state, DWORD logical, bool reversed)
{
    if (!reversed) return logical;
    switch (state) {
    case D3DRS_ZFUNC: return reversed_compare(logical);
    case D3DRS_DEPTHBIAS:
    case D3DRS_SLOPESCALEDEPTHBIAS: return reversed_bias_bits(logical);
    default: return logical;
    }
}

uint32_t bytecode_hash(IDirect3DVertexShader9 *vs)
{
    UINT size = 0;
    if (vs == nullptr || FAILED(vs->GetFunction(nullptr, &size)) || size == 0) return 0;
    uint8_t *const code = new uint8_t[size];
    uint32_t h = 0;
    if (SUCCEEDED(vs->GetFunction(code, &size))) {
        h = 0x811c9dc5u;
        for (UINT i = 0; i < size; i++) h = (h ^ code[i]) * 0x01000193u;
    }
    delete[] code;
    return h;
}

void miss(const char *what, uintptr_t ret)
{
    g_misses++;
    if (++g_misses_total > kMissLogs) return;
    char caller[96] = "-";
    if (ret != 0) describe_code_address(reinterpret_cast<void *>(ret), caller, sizeof caller);
    MC2VR_LOG("depth: MISS #%llu: %s (surface %p) | caller=%s", (unsigned long long)g_misses_total, what,
              (void *)g_bound, caller);
}

// The device's compare as it stands must be the translation of the logical
// one (a state block or anything else past the vtable would show here).
void check_device_compare(uintptr_t ret)
{
    DWORD f = 0;
    if (g_device != nullptr && SUCCEEDED(g_device->GetRenderState(D3DRS_ZFUNC, &f)) &&
        f != physical_of(D3DRS_ZFUNC, g_logical.zfunc, g_mapping_reversed)) {
        char what[96];
        std::snprintf(what, sizeof what, "device ZFUNC %lu, logical %lu", (unsigned long)f,
                      (unsigned long)g_logical.zfunc);
        miss(what, ret);
    }
}

// The screen-space depth flag, when one of ours is bound and the register
// doesn't hold the current value.
void ensure_flag()
{
    if (g_vs_kind != VsKind::ScreenOurs || g_svc.set_vs_constant == nullptr) return;
    if (g_flag_valid && g_flag_value == g_mapping_reversed) return;
    const float v[4] = {g_mapping_reversed ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f};
    g_svc.set_vs_constant(kReversedDepthRegister, v, 1);
    g_flag_valid = true;
    g_flag_value = g_mapping_reversed;
    g_flag_uploads++;
}

// The physical depth state for the current mapping, from the logical state.
void issue()
{
    if (g_svc.set_render_state == nullptr) return;
    g_svc.set_render_state(D3DRS_ZFUNC, physical_of(D3DRS_ZFUNC, g_logical.zfunc, g_mapping_reversed));
    g_svc.set_render_state(D3DRS_DEPTHBIAS, physical_of(D3DRS_DEPTHBIAS, g_logical.depthBias, g_mapping_reversed));
    g_svc.set_render_state(D3DRS_SLOPESCALEDEPTHBIAS,
                           physical_of(D3DRS_SLOPESCALEDEPTHBIAS, g_logical.slopeScaleBias, g_mapping_reversed));
    g_reissues++;
}

// The device's state past the vtable (CreateDevice, Reset, a state block):
// the bound vertex shader and ZENABLE read back; the flag register unknown.
void read_device_state()
{
    DWORD z = 0;
    if (g_device != nullptr && SUCCEEDED(g_device->GetRenderState(D3DRS_ZENABLE, &z))) g_zenable = z;
    IDirect3DVertexShader9 *vs = nullptr;
    if (g_device != nullptr && SUCCEEDED(g_device->GetVertexShader(&vs)) && vs != nullptr) {
        vs->Release();  // identity only; the device holds it
    }
    g_vs = vs;
    g_vs_kind = classify(vs);
    g_flag_valid = false;
}

void restart(IDirect3DDevice9 *device)
{
    g_device = device;
    g_logical = LogicalDepthState{};
    g_mapping_reversed = false;  // the device's defaults are the stock sense
    g_bound = nullptr;
    g_bound_kind = DepthKind::None;
    read_device_state();
    IDirect3DSurface9 *ds = nullptr;
    if (SUCCEEDED(device->GetDepthStencilSurface(&ds)) && ds != nullptr) {
        ds->Release();  // identity only; the device holds it
    }
    on_depth_bound(ds);
    ensure_flag();
}

} // namespace

bool is_reversed_surface(IDirect3DSurface9 *surface)
{
    return surface != nullptr && surface != game::render_shell()->shadowSurface && surface != hud::depth_surface() &&
           surface != gui_layer_targets::depth_surface();  // 2D targets: standard depth
}

void on_device(IDirect3DDevice9 *device, DeviceServices services)
{
    g_svc = services;
    restart(device);
    MC2VR_LOG("depth: reversed-Z at the device: depth surface %p %s; screen-space depth flag in VS c%u",
              (void *)g_bound, g_mapping_reversed ? "reversed" : "not reversed", (unsigned)kReversedDepthRegister);
}

void on_reset_done(IDirect3DDevice9 *device)
{
    restart(device);
}

DWORD on_set_render_state(D3DRENDERSTATETYPE state, DWORD value, uintptr_t ret, const uint32_t *stack)
{
    switch (state) {
    case D3DRS_ZFUNC: g_logical.zfunc = value; break;
    case D3DRS_DEPTHBIAS: g_logical.depthBias = value; break;
    case D3DRS_SLOPESCALEDEPTHBIAS: g_logical.slopeScaleBias = value; break;
    case D3DRS_ZENABLE: g_zenable = value; return value;
    default: return value;
    }
    const DWORD out = physical_of(state, value, g_mapping_reversed);
    if (out != value) {
        (state == D3DRS_ZFUNC ? g_remapped : g_bias_flipped)++;
    }
    depth_census::on_render_state(g_bound, g_mapping_reversed, state, value, out, ret, stack);  // debug tap
    return out;
}

float on_clear(DWORD flags, D3DCOLOR color, float z, uintptr_t ret, const uint32_t *stack)
{
    float out = z;
    const bool reversed = g_bound_kind == DepthKind::Reversed;
    if ((flags & D3DCLEAR_ZBUFFER) != 0 && reversed) {
        out = reversed_clear_z(z);
        g_clears_flipped++;
        if (out == 1.0f) miss("Clear Z = 1 on a reversed surface after translation", ret);
        check_device_compare(ret);
    }
    depth_census::on_clear(g_bound, reversed, flags, color, z, out, ret, stack);  // debug tap
    return out;
}

void on_depth_bound(IDirect3DSurface9 *physical)
{
    g_bound = physical;
    g_bound_kind = classify(physical);
    g_binds[(uint32_t)g_bound_kind]++;
    if (g_bound_kind == DepthKind::None) {
        return;  // no depth test: the physical state stays as it is
    }
    const bool reversed = g_bound_kind == DepthKind::Reversed;
    if (reversed != g_mapping_reversed) {
        g_mapping_reversed = reversed;
        issue();
        ensure_flag();
    }
}

void on_vertex_shader(IDirect3DVertexShader9 *vs)
{
    if (vs != g_vs) {
        g_vs = vs;
        g_vs_kind = classify(vs);
    }
    ensure_flag();
}

void on_vs_constants(uint32_t start, uint32_t count)
{
    if (start <= kReversedDepthRegister && kReversedDepthRegister < start + count) {
        g_flag_valid = false;
        ensure_flag();
    }
}

void on_record_draw(uint8_t view_type)
{
    const uint32_t vt = view_type < kViewTypes ? view_type : kViewTypes - 1;
    const bool test = g_zenable != D3DZB_FALSE && g_bound_kind == DepthKind::Reversed;
    if (test) {
        switch (g_vs_kind) {
        case VsKind::Camera: g_draws_camera[vt]++; break;
        case VsKind::ScreenOurs: g_draws_screen[vt]++; break;
        default: {
            g_draws_missed[vt]++;
            if (g_misses_total < kMissLogs) {
                char what[128];
                std::snprintf(what, sizeof what,
                              "draw in view type %u depth-tests with an unflipped screen-space depth (VS %08x%s)",
                              (unsigned)view_type, (unsigned)bytecode_hash(g_vs),
                              g_vs == nullptr ? ", fixed function" : "");
                miss(what, 0);
            } else {
                g_misses++;
                g_misses_total++;
            }
            break;
        }
        }
    }
    depth_census::on_draw(view_type, g_bound_kind == DepthKind::Reversed, g_bound_kind == DepthKind::None,
                          g_zenable != D3DZB_FALSE, g_vs_kind != VsKind::Camera, g_vs);  // debug tap
}

void reassert()
{
    read_device_state();
    issue();
    ensure_flag();
    check_device_compare((uintptr_t)__builtin_return_address(0));
}

void on_scene_depth_created(IDirect3DSurface9 *depth)
{
    D3DSURFACE_DESC desc{};
    if (depth == nullptr || FAILED(depth->GetDesc(&desc))) {
        fatal("depth: the scene depth surface has no description");
    }
    // DXVK answers ID3D9VkInteropTexture on a surface with its image's
    // interop object (D3D9Surface::QueryInterface).
    dxvk::ID3D9VkInteropTexture *vk = nullptr;
    if (FAILED(depth->QueryInterface(dxvk::kIID_InteropTexture, reinterpret_cast<void **>(&vk))) || vk == nullptr) {
        fatal("depth: the scene depth surface %p answers no ID3D9VkInteropTexture (not DXVK?)", (void *)depth);
    }
    VkImageCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    VkImage image = VK_NULL_HANDLE;
    const HRESULT hr = vk->GetVulkanImageInfo(&image, nullptr, &info);
    vk->Release();
    if (FAILED(hr) || image == VK_NULL_HANDLE) {
        fatal("depth: GetVulkanImageInfo on the scene depth failed (hr=0x%08lx)", (unsigned long)hr);
    }
    if (info.format != VK_FORMAT_D32_SFLOAT_S8_UINT) {
        fatal("depth: the scene depth (D3D format %u) is VkFormat %u, not VK_FORMAT_D32_SFLOAT_S8_UINT (%u): "
              "reversed-Z needs a float depth buffer. DXVK's d3d9.useD32forD24 (DXVK_CONFIG, set by the "
              "launcher) did not take effect",
              (unsigned)desc.Format, (unsigned)info.format, (unsigned)VK_FORMAT_D32_SFLOAT_S8_UINT);
    }
    MC2VR_LOG("depth: scene depth %p %ux%u: D3D format %u -> VkFormat %u (VK_FORMAT_D32_SFLOAT_S8_UINT), "
              "%u samples, reversed-Z",
              (void *)depth, desc.Width, desc.Height, (unsigned)desc.Format, (unsigned)info.format,
              (unsigned)info.samples);
}

void report_window()
{
    MC2VR_LOG("depth: window: compares remapped=%llu biases flipped=%llu clears flipped=%llu reissues=%llu "
              "flagUploads=%llu misses=%llu | binds reversed=%llu standard=%llu none=%llu",
              (unsigned long long)g_remapped, (unsigned long long)g_bias_flipped,
              (unsigned long long)g_clears_flipped, (unsigned long long)g_reissues,
              (unsigned long long)g_flag_uploads, (unsigned long long)g_misses,
              (unsigned long long)g_binds[(uint32_t)DepthKind::Reversed],
              (unsigned long long)g_binds[(uint32_t)DepthKind::Standard],
              (unsigned long long)g_binds[(uint32_t)DepthKind::None]);
    char line[1024];
    int n = 0;
    for (uint32_t vt = 0; vt < kViewTypes; vt++) {
        if (g_draws_camera[vt] == 0 && g_draws_screen[vt] == 0 && g_draws_missed[vt] == 0) continue;
        n += std::snprintf(line + n, sizeof line - n, " vt%u=%llu/%llu/%llu", vt,
                           (unsigned long long)g_draws_camera[vt], (unsigned long long)g_draws_screen[vt],
                           (unsigned long long)g_draws_missed[vt]);
        if (n >= (int)sizeof line) break;
    }
    MC2VR_LOG("depth: draws depth-testing a reversed surface by view type (camera/screen/missed):%s",
              n > 0 ? line : " none");
    g_remapped = g_bias_flipped = g_clears_flipped = g_reissues = g_flag_uploads = g_misses = 0;
    g_binds[0] = g_binds[1] = g_binds[2] = 0;
    std::memset(g_draws_camera, 0, sizeof g_draws_camera);
    std::memset(g_draws_screen, 0, sizeof g_draws_screen);
    std::memset(g_draws_missed, 0, sizeof g_draws_missed);
}

} // namespace mc2vr::reversed_z
