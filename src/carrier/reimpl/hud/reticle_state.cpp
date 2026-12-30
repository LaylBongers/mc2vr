// Reticle_UpdateState — see reticle_state.hpp.

#include "reimpl/hud/reticle_state.hpp"

#include "game/render_shell.hpp"
#include "game/weapons.hpp"
#include "log.hpp"
#include "vr/hud.hpp"

namespace mc2vr::reimpl {

namespace {

using namespace game;

template <class T> T at(const uint8_t *p, uintptr_t off) { return *reinterpret_cast<const T *>(p + off); }

const uint8_t *find(uintptr_t store, uint32_t handle)
{
    return ComponentStore_FindData(reinterpret_cast<const void *>(store), handle);
}

// The light-userdata setter (thunk 0x0059f570 -> native 0x024fb830),
// transcribed: the key, the value (tag 2), GuiVarTable_Store.
bool set_light_userdata(GuiVarTable *t, const char *key, uint32_t value)
{
    if (lua_checkstack(1, t->L) != 0) lua_pushstring(t->L, key);
    if (lua_checkstack(1, t->L) != 0) {
        LuaState *L = t->L;
        L->top->value = value;
        L->top->tt = kLuaLightUserdata;
        L->top++;
    }
    GuiVarTable_Store(t);
    return true;
}

const char *reticle_type(uint32_t type)
{
    switch (type) {
    case 1: return "Homing";
    case 3: return "Laser";
    case 4: return "None";
    default: return "Normal";
    }
}

// The current gun's lock-on radius, or the stinger reticle's size on view 1.
void publish_lock_on(GuiVarTable *t, const ReticleState *self)
{
    const uint8_t *lock = find(g_Store_WeaponLockOn, self->current);
    if (lock == nullptr || at<int32_t>(lock, 0) == 3) return;
    uint8_t **record = Relation_GetRecordOrDefault(reinterpret_cast<const void *>(g_Rel_00df8b90), self->x20);
    if (*record == nullptr) {
        GuiVarTable_SetNumber(t, "nMaxLockOnRadius", 3.0f);
        return;
    }
    const float r = Float_TanTable(at<float>(lock, 8) * g_DegToRad::get()) * 10.0f;
    const RenderShell *const shell = render_shell_b();
    const ViewContext &view1 = shell->views[1].ctx;
    const bool hud_16x9 = hud::layout_16x9();
    const int32_t width = hud_16x9 ? static_cast<int32_t>(hud::kLayoutW) : view1.vpW;
    const int32_t height = hud_16x9 ? static_cast<int32_t>(hud::kLayoutH) : view1.vpH;
    alignas(16) float projection[16];
    Camera_BuildProjection(projection, reinterpret_cast<const uint8_t *>(&view1));
    alignas(16) const float side[4] = {-0.0f - r, 0.0f, 10.0f, 1.0f};
    alignas(16) float side_out[4];
    D3DXVec4Transform(side_out, side, projection);
    alignas(16) const float up[4] = {0.0f, r, 10.0f, 1.0f};
    alignas(16) float up_out[4];
    D3DXVec4Transform(up_out, up, projection);
    GuiVarTable_SetNumber(t, "nStingerReticleWidth", 1.0f / side_out[3] * side_out[0] * static_cast<float>(width));
    GuiVarTable_SetNumber(t, "nStingerReticleHeight", 1.0f / up_out[3] * up_out[1] * static_cast<float>(height));
}

// uNewCurrentGun's value for a gun: its weapon-UI record's icon, 1 for a gun
// without a record, number 0 for none.
void publish_gun(GuiVarTable *t, const char *key, uint32_t gun, const uint8_t *ui)
{
    if (ui != nullptr) {
        set_light_userdata(t, key, at<uint32_t>(ui, 0));
    } else if (gun == 0) {
        GuiVarTable_SetNumber(t, key, 0.0f);
    } else {
        set_light_userdata(t, key, 1);
    }
}

} // namespace

ReticleStateVr *reticle_vr(ReticleState *self)
{
    auto *state = reinterpret_cast<ReticleStateVr *>(self);
    if (state->vr_magic != ReticleStateVr::kVrMagic) {
        fatal("hud weapons: publisher %p wasn't allocated by our ReticleState_Create", static_cast<void *>(self));
    }
    return state;
}

void *ReticleState_Create()
{
    // The stock 0x40 bytes, then the VR members.
    auto *state = static_cast<ReticleStateVr *>(Mem_Alloc(0, 0, sizeof(ReticleStateVr), 1));
    if (state == nullptr) return nullptr;
    auto *p = reinterpret_cast<uint8_t *>(state);
    *reinterpret_cast<uint32_t *>(p + event_publisher::kX0c) = 0;
    *reinterpret_cast<uint16_t *>(p + event_publisher::kX18) = 0;
    *reinterpret_cast<uint32_t *>(p + event_publisher::kVtbl) = kVtbl_ReticleState;
    *reinterpret_cast<uint32_t *>(p + event_publisher::kX08) = 7;
    state->vr_magic = ReticleStateVr::kVrMagic;
    state->hands_applies = false;
    state->hand_aimed = false;
    state->hand_gun[0] = state->hand_gun[1] = 0;
    return state;
}

void Reticle_UpdateState(ReticleState *self, LuaState *const *lua, uint32_t)
{
    GuiVarTable t{};
    GuiVarTable_Begin(lua, 3, &t, 3);

    if (self->dirty & kReticleDirtyCurrent) {
        const uint8_t *ui = find(g_Store_WeaponUi, self->current);
        publish_gun(&t, "uNewCurrentGun", self->current, ui);
        if (ui != nullptr) {
            GuiVarTable_SetString(&t, "sReticleType", reticle_type(at<uint32_t>(ui, 0xc)));
            GuiVarTable_SetString(&t, "sReticleHealthType", at<uint32_t>(ui, 8) == 1 ? "straight (bottom)" : "curved");
            set_light_userdata(&t, "uReticleTexture", at<uint32_t>(ui, 4));
            GuiVarTable_SetBool(&t, "bReticleCrosshair", ui[0x14] != 0 ? 1u : 0u);
        } else {
            GuiVarTable_SetString(&t, "sReticleType", self->current == 0 ? "None" : "Normal");
        }
        set_light_userdata(&t, "uNewCurrentGunGuid", self->current);
        publish_lock_on(&t, self);
    }

    if (self->dirty & kReticleDirtySecondary) {
        const uint8_t *ui = find(g_Store_WeaponUi, self->secondary);
        if (ui != nullptr) {
            set_light_userdata(&t, "uNewCurrentExplosive", at<uint32_t>(ui, 0));
        } else {
            GuiVarTable_SetNumber(&t, "uNewCurrentExplosive", 0.0f);
        }
        set_light_userdata(&t, "uNewCurrentExplosiveGuid", self->secondary);
    }

    // VR: the hands' guns, on every event while per-hand data applies.
    const ReticleStateVr *state = reticle_vr(self);
    if (state->hands_applies) {
        const uint32_t *hands = state->hand_gun;
        static constexpr const char *kKeys[2][2] = {
            {"uLeftHandGun", "uLeftHandGunGuid"},
            {"uRightHandGun", "uRightHandGunGuid"},
        };
        for (int h = 0; h < 2; h++) {
            publish_gun(&t, kKeys[h][0], hands[h], find(g_Store_WeaponUi, hands[h]));
            set_light_userdata(&t, kKeys[h][1], hands[h]);
        }
    }

    if (t.active != 0 && t.count > 0) GuiVarTable_End(&t.count, &t.L);
}

} // namespace mc2vr::reimpl
