// See script_api.hpp.

#include "vr/script_api.hpp"

#include "game/gui.hpp"
#include "game/hud.hpp"
#include "game/player.hpp"
#include "log.hpp"
#include "vr/gui_layers.hpp"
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

struct Entry {
    const char *name;
    game::LuaCFunction fn;
};
constexpr Entry kVr[] = {
    {"IsHandAimed", &Vr_IsHandAimed},
    {"SetWidgetLayer", &Vr_SetWidgetLayer},
    {"IsActive", &Vr_IsActive},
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
    MC2VR_LOG("script_api: registered the Vr module (%u functions) in lua_State %p",
              (unsigned)(sizeof(kVr) / sizeof(kVr[0])), (void *)L);
}

} // namespace mc2vr::script_api
