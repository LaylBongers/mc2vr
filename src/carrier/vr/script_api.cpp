// See script_api.hpp.

#include "vr/script_api.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "game/gui.hpp"
#include "game/hud.hpp"
#include "game/lti.hpp"
#include "game/player.hpp"
#include "log.hpp"
#include "vr/gui_layers.hpp"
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
// layer ("gun_left" / "gun_right"; "" or nil: back to the HUD) (vr/gui_layers,
// docs/gui_layers.md). uId as the GUI bindings take it (light userdata, read
// and resolved like LuaGuiInternal_SetWidgetVisible). No results.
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

// Vr.IsActive(): whether widget layers are in use (the HMD in use: the HUD layer).
int Vr_IsActive(game::LuaState *L)
{
    const bool active = gui_layers::active();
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

// Vr.SetSupportList(sName, sIcon, sDesignator, sReason, ...): the support
// menu's list for the support slot, flat, four values per entry
// (MrxVrSupport.Refresh, docs/support_slot.md). No results.
int Vr_SetSupportList(game::LuaState *L)
{
    const int nargs = (int)(L->top - L->base);
    support_slot::Entry entries[support_slot::kMaxEntries];
    int n = 0;
    for (int i = 1; i + 3 <= nargs && n < support_slot::kMaxEntries; i += 4, n++) {
        entries[n] = support_slot::Entry{arg_string(L, i), arg_string(L, i + 1), arg_string(L, i + 2),
                                         arg_string(L, i + 3)};
    }
    support_slot::on_list(entries, n);
    return 0;
}

// Vr.SupportActivated(nHand, bOk, sReason): MrxVrSupport.Activate's answer.
// No results.
int Vr_SupportActivated(game::LuaState *L)
{
    const int hand = std::atoi(arg_string(L, 1));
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
    MC2VR_LOG("script_api: registered the Vr module (%u functions) in lua_State %p",
              (unsigned)(sizeof(kVr) / sizeof(kVr[0])), (void *)L);
}

bool call_module(const char *module, const char *function, const float *args, int nargs)
{
    uint8_t *const system = game::g_ScriptSystem::get();
    game::LuaState *L =
        system != nullptr ? *reinterpret_cast<game::LuaState **>(system + game::kScriptSystemCallState) : nullptr;
    if (!g_lua_ready || L == nullptr) {
        MC2VR_LOG("script_api: %s.%s not called: no script state yet", module, function);
        return false;
    }
    if (game::lua_checkstack(nargs, L) == 0) {
        MC2VR_LOG("script_api: %s.%s not called: no Lua stack room", module, function);
        return false;
    }
    for (int i = 0; i < nargs; i++) push_number(L, args[i]);
    const bool called = game::Script_CallModuleFunction(game::Lti_LazyNameHash(module), function, &L, nargs, 0, 1);
    char list[64] = "";
    size_t len = 0;
    for (int i = 0; i < nargs && len < sizeof list; i++) {
        const int m = snprintf(list + len, sizeof list - len, "%s%g", i > 0 ? ", " : "", (double)args[i]);
        if (m > 0) len += (size_t)m;
    }
    MC2VR_LOG("script_api: %s.%s(%s) %s", module, function, list,
              called ? "deferred to the script update" : "NOT CALLED (module not loaded or no such function)");
    return called;
}

} // namespace mc2vr::script_api
