// See script_api.hpp.

#include "vr/script_api.hpp"

#include <cstdio>
#include <cstring>

#include "game/gui.hpp"
#include "game/hud.hpp"
#include "game/lti.hpp"
#include "game/player.hpp"
#include "log.hpp"
#include "vr/gui_layers.hpp"
#include "vr/render_size.hpp"
#include "vr/support_slot.hpp"
#include "vr/weapons.hpp"

namespace mc2vr::script_api {

namespace {

// Lua C functions get LUA_MINSTACK free slots: pushing one result needs no check.
void push_boolean(game::LuaState *L, bool b)
{
    L->top->value = b ? 1 : 0;
    L->top->tt = game::kLuaBoolean;
    L->top++;
}

// Vr.IsHandAimed(uGun): a gun handle (light userdata, as the engine's
// uNewCurrentGunGuid); nil or a non-handle reads as no gun.
int Vr_IsHandAimed(game::LuaState *L)
{
    uint32_t gun = 0;
    if (game::LuaArg_GetHandle(1, reinterpret_cast<void *const *>(&L), &gun) == 0) gun = 0;
    const bool aimed = weapons::hand_aimed(gun);
    static int logged = 0;
    if (logged < 20) {
        logged++;
        MC2VR_LOG("script_api: Vr.IsHandAimed(%08x) -> %d", gun, aimed ? 1 : 0);
    }
    push_boolean(L, aimed);
    return 1;
}

// Vr.SetWidgetLayer(uId, sLayer): moves the widget's subtree into a render
// layer ("gun_left" / "gun_right" / "secondary" / "support"; "" or nil: back
// to the HUD) (vr/gui_layers, docs/gui_layers.md). uId as the GUI bindings
// take it (light userdata, read and resolved like LuaGuiInternal_SetWidgetVisible). No results.
int Vr_SetWidgetLayer(game::LuaState *L)
{
    void *const *const lua = reinterpret_cast<void *const *>(&L);
    uint32_t uid = 0;
    const bool have_uid = game::LuaArg_GetLightUserdata(1, lua, &uid) != 0;
    const char *name = nullptr;
    if (game::LuaArg_GetString(2, lua, &name) == 0) name = nullptr;
    const uint8_t *const mgr = game::g_GuiMgr::get();
    const game::GuiWidgetTable *const table =
        mgr != nullptr ? *reinterpret_cast<game::GuiWidgetTable *const *>(mgr + game::kGuiMgrWidgetTable) : nullptr;
    const game::Widget *const widget = have_uid ? game::widget_by_uid(table, (int32_t)uid) : nullptr;
    const gui_layers::Layer layer = gui_layers::layer_by_name(name);
    if (widget != nullptr) gui_layers::set_widget_layer(uid, widget, layer);
    static int logged = 0;
    if (logged < 20) {
        logged++;
        MC2VR_LOG("script_api: Vr.SetWidgetLayer(%d, \"%s\") -> %s%s", have_uid ? (int)uid : -1,
                  name != nullptr ? name : "(nil)", layer != gui_layers::kNone ? gui_layers::layer_name(layer) : "none",
                  widget != nullptr ? "" : " (no such widget, ignored)");
    }
    return 0;
}

// Vr.IsActive(): whether VR (the HMD) is in use.
int Vr_IsActive(game::LuaState *L)
{
    const bool active = render_size::hmd_in_use();
    static int logged = 0;
    if (logged < 20) {
        logged++;
        MC2VR_LOG("script_api: Vr.IsActive() -> %d", active ? 1 : 0);
    }
    push_boolean(L, active);
    return 1;
}

void push_number(game::LuaState *L, float v)
{
    std::memcpy(&L->top->value, &v, sizeof v);
    L->top->tt = game::kLuaNumber;
    L->top++;
}

// An argument as a string ("" = nil or another type); a number is
// converted (LuaArg_GetString converts in place).
const char *arg_string(game::LuaState *&L, int index)
{
    const char *s = nullptr;
    if (game::LuaArg_GetString(index, reinterpret_cast<void *const *>(&L), &s) == 0 || s == nullptr) return "";
    return s;
}

// An argument as a Lua number (no stack mutation).
bool arg_number(game::LuaState *L, int index, float *out)
{
    const int nargs = (int)(L->top - L->base);
    if (index < 1 || index > nargs) return false;
    const game::LuaValue &v = L->base[index - 1];
    if (v.tt != game::kLuaNumber) return false;
    std::memcpy(out, &v.value, sizeof *out);
    return true;
}

void read_string_field(game::LuaState *&L, int table_idx, const char *key, char *dst, size_t n)
{
    game::lua_getfield(L, table_idx, key);
    const int val_idx = (int)(L->top - L->base);
    snprintf(dst, n, "%s", arg_string(L, val_idx));
    game::lua_settop(L, table_idx);
}

// Vr.SetSupportList(tEntries): the support menu's list for the support slot,
// as a Lua array of {name, icon, designator, reason} tables
// (MrxVrSupport.Refresh, docs/support_slot.md). No results.
int Vr_SetSupportList(game::LuaState *L)
{
    const int nargs = (int)(L->top - L->base);
    if (nargs < 1 || L->base[0].tt != game::kLuaTable) {
        support_slot::on_list(nullptr, 0);
        return 0;
    }
    const uint32_t raw_n = game::lua_objlen(L, 1);
    int n = static_cast<int>(raw_n);
    if (n > support_slot::kMaxEntries) {
        static bool warned = false;
        if (!warned) {
            warned = true;
            MC2VR_LOG("script_api: Vr.SetSupportList has %u entries (max %d); truncating", raw_n,
                      support_slot::kMaxEntries);
        }
        n = support_slot::kMaxEntries;
    }
    if (n == 0 || game::lua_checkstack(4, L) == 0) {
        support_slot::on_list(nullptr, 0);
        return 0;
    }
    struct Buf {
        char name[96], icon[64], designator[48], reason[64];
    };
    Buf bufs[support_slot::kMaxEntries];
    support_slot::Entry entries[support_slot::kMaxEntries];
    const int base_top = nargs;
    int out_n = 0;
    for (int i = 0; i < n; i++) {
        game::lua_rawgeti(L, 1, i + 1);
        const int entry_idx = base_top + 1;
        if (L->top[-1].tt == game::kLuaTable) {
            Buf &b = bufs[out_n];
            read_string_field(L, entry_idx, "name", b.name, sizeof b.name);
            read_string_field(L, entry_idx, "icon", b.icon, sizeof b.icon);
            read_string_field(L, entry_idx, "designator", b.designator, sizeof b.designator);
            read_string_field(L, entry_idx, "reason", b.reason, sizeof b.reason);
            entries[out_n++] = support_slot::Entry{b.name, b.icon, b.designator, b.reason};
        }
        game::lua_settop(L, base_top);
    }
    support_slot::on_list(entries, out_n);
    return 0;
}

// Vr.SupportActivated(nHand, bOk, sReason): MrxVrSupport.Activate's result
// (reported synchronously during call_module). No results.
int Vr_SupportActivated(game::LuaState *L)
{
    float hand_f = -1.0f;
    const int hand = arg_number(L, 1, &hand_f) ? static_cast<int>(hand_f) : -1;
    uint8_t ok = 0;
    if (game::LuaArg_GetBool(2, reinterpret_cast<void *const *>(&L), &ok) == 0) ok = 0;
    const char *reason = arg_string(L, 3);
    MC2VR_LOG("script_api: Vr.SupportActivated(%d, %d, \"%s\")", hand, ok ? 1 : 0, reason);
    support_slot::on_activated(hand, ok != 0, reason);
    return 0;
}

// Vr.Log(sText): a line from our own scripts in the carrier log (their
// errors: the engine's protected call drops them silently,
// reverse_engineering/script_calls.md). No results.
int Vr_Log(game::LuaState *L)
{
    MC2VR_LOG("script: %s", arg_string(L, 1));
    return 0;
}

bool g_lua_ready = false;

struct Entry {
    const char *name;
    game::LuaCFunction fn;
};
constexpr Entry kVr[] = {
    {"IsHandAimed", &Vr_IsHandAimed},
    {"SetWidgetLayer", &Vr_SetWidgetLayer},
    {"IsActive", &Vr_IsActive},
    {"SetSupportList", &Vr_SetSupportList},
    {"SupportActivated", &Vr_SupportActivated},
    {"Log", &Vr_Log},
};

} // namespace

void on_lua_state_ready(game::LuaState *L)
{
    game::lua_createtable(L, 0, (int)(sizeof(kVr) / sizeof(kVr[0])));
    for (const Entry &e : kVr) {
        game::lua_pushcclosure(L, 0, e.fn);
        game::lua_setfield(L, -2, e.name);
    }
    game::lua_setfield(L, game::kLuaGlobalsIndex, "Vr");
    g_lua_ready = true;
    support_slot::on_world_reset();
    MC2VR_LOG("script_api: registered the Vr module (%u functions) in lua_State %p",
              (unsigned)(sizeof(kVr) / sizeof(kVr[0])), (void *)L);
}

bool call_module(const char *module, const char *function, const CallArg *args, int nargs, bool log_success)
{
    uint8_t *const system = game::g_ScriptSystem::get();
    game::LuaState *L =
        system != nullptr ? *reinterpret_cast<game::LuaState **>(system + game::kScriptSystemCallState) : nullptr;
    if (!g_lua_ready || L == nullptr) {
        MC2VR_LOG("script_api: %s.%s not called: no script state yet", module, function);
        return false;
    }
    // Reset the call state's stack to base before pushing, as the engine's
    // by-name callers do (Script_PrepareCallState / Script_ResetCallStack).
    game::lua_settop(L, 0);
    if (game::lua_checkstack(nargs, L) == 0) {
        MC2VR_LOG("script_api: %s.%s not called: no Lua stack room", module, function);
        return false;
    }
    for (int i = 0; i < nargs; i++) {
        if (args[i].kind == CallArg::Kind::kString) {
            game::lua_pushstring(L, args[i].string != nullptr ? args[i].string : "");
        } else {
            push_number(L, args[i].number);
        }
    }
    const bool called = game::Script_CallModuleFunction(game::Lti_LazyNameHash(module), function, &L, nargs, 0, 0);
    if (!called || log_success) {
        char list[128] = "";
        size_t len = 0;
        for (int i = 0; i < nargs && len < sizeof list; i++) {
            int m = 0;
            if (args[i].kind == CallArg::Kind::kString) {
                m = snprintf(list + len, sizeof list - len, "%s\"%s\"", i > 0 ? ", " : "",
                             args[i].string != nullptr ? args[i].string : "");
            } else {
                m = snprintf(list + len, sizeof list - len, "%s%g", i > 0 ? ", " : "", (double)args[i].number);
            }
            if (m > 0) len += (size_t)m;
        }
        MC2VR_LOG("script_api: %s.%s(%s) %s", module, function, list,
                  called ? "ran" : "NOT CALLED (module not loaded or no such function)");
    }
    return called;
}

bool call_module(const char *module, const char *function, const float *args, int nargs)
{
    constexpr int kMaxInline = 16;
    if (nargs < 0) nargs = 0;
    if (nargs > kMaxInline) nargs = kMaxInline;
    CallArg buf[kMaxInline];
    for (int i = 0; i < nargs; i++) buf[i] = CallArg::num(args[i]);
    return call_module(module, function, buf, nargs, true);
}

} // namespace mc2vr::script_api
