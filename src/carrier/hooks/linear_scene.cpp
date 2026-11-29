// The linear pipeline's scene twins — see linear_scene.hpp.

#include "hooks/linear_scene.hpp"

#include <cstdint>
#include <cstring>
#include <vector>

#include "game/render_shell.hpp"
#include "hooks/ps_output_decode.hpp"
#include "hooks/shader_reimpl.hpp"
#include "log.hpp"

namespace mc2vr::hooks::linear_scene {

namespace {

struct Twin {
    IDirect3DPixelShader9 *original;
    IDirect3DPixelShader9 *twin;  // nullptr: bind the original (one of ours, or the patch refused)
    UINT size;
};
std::vector<Twin> g_twins;
CreatePs g_create = nullptr;
IDirect3DPixelShader9 *g_game_ps = nullptr, *g_bound = nullptr;
bool g_scene = false;
unsigned long long w_twinned_binds = 0, w_binds = 0;
unsigned g_created = 0, g_refused = 0, g_ours = 0;

const Twin &twin_for(IDirect3DPixelShader9 *ps)
{
    UINT size = 0;
    ps->GetFunction(nullptr, &size);
    for (size_t k = 0; k < g_twins.size(); k++) {
        Twin &t = g_twins[k];
        if (t.original != ps) continue;
        if (t.size == size) return t;
        // The object was reused for another shader: forget the old twin.
        if (t.twin != nullptr) t.twin->Release();
        g_twins.erase(g_twins.begin() + (long)k);
        break;
    }
    Twin t{ps, nullptr, size};
    if (shader_reimpl::is_linear(ps)) {
        g_ours++;
    } else {
        std::vector<uint32_t> code(size / 4);
        if (size >= 8 && SUCCEEDED(ps->GetFunction(code.data(), &size))) {
            const std::vector<uint32_t> patched = ps_output_decode::patch(code.data(), code.size());
            if (!patched.empty() && g_create != nullptr) t.twin = g_create(reinterpret_cast<const DWORD *>(patched.data()));
        }
        if (t.twin != nullptr) {
            g_created++;
        } else {
            g_refused++;
            const char *name = shader_reimpl::name_of(ps);
            MC2VR_LOG("linear: no scene twin for pixel shader %p (%s, %u bytes): its gamma-space output is kept", ps,
                      name ? name : "the game's", size);
        }
    }
    g_twins.push_back(t);
    return g_twins.back();
}

IDirect3DPixelShader9 *choose(IDirect3DPixelShader9 *ps)
{
    if (ps == nullptr || !g_scene || !shader_reimpl::linear_pipeline()) return ps;
    w_binds++;
    const Twin &t = twin_for(ps);
    if (t.twin == nullptr) return ps;
    w_twinned_binds++;
    return t.twin;
}

} // namespace

void on_device(CreatePs create)
{
    g_create = create;
    on_reset();
}

void on_reset()
{
    for (Twin &t : g_twins) {
        if (t.twin != nullptr) t.twin->Release();
    }
    g_twins.clear();
    g_game_ps = g_bound = nullptr;
    g_scene = false;
}

IDirect3DPixelShader9 *on_set_ps(IDirect3DPixelShader9 *ps)
{
    g_game_ps = ps;
    g_bound = choose(ps);
    return g_bound;
}

bool on_set_rt0(IDirect3DSurface9 *surface)
{
    uint8_t *const shell = game::g_RenderShellPtrB::get();
    IDirect3DSurface9 *const scene =
        shell != nullptr ? *reinterpret_cast<IDirect3DSurface9 **>(shell + game::kRenderShellRT0Surface) : nullptr;
    const bool now = surface != nullptr && surface == scene;
    if (now == g_scene) return false;
    g_scene = now;
    IDirect3DPixelShader9 *const b = choose(g_game_ps);
    if (b == g_bound) return false;
    g_bound = b;
    return true;
}

IDirect3DPixelShader9 *bound()
{
    return g_bound;
}

void report_window()
{
    if (!shader_reimpl::linear_pipeline()) return;
    MC2VR_LOG("linear: scene binds %llu, %llu of them twinned | twins %u, ours (linear) %u, refused %u", w_binds,
              w_twinned_binds, g_created, g_ours, g_refused);
    w_binds = w_twinned_binds = 0;
}

} // namespace mc2vr::hooks::linear_scene
