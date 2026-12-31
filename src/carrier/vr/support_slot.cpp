// The support slot — see support_slot.hpp and docs/support_slot.md. Links,
// poses and the by-hand throw are the body slots' (body_slot.hpp).

#include "vr/support_slot.hpp"

#include <cstdio>
#include <cstring>

#include "game/animation.hpp"
#include "game/objects.hpp"
#include "game/weapons.hpp"
#include "log.hpp"
#include "reimpl/weapons/inventory_draw.hpp"
#include "vr/body_slot.hpp"
#include "vr/hand_use.hpp"
#include "vr/interaction.hpp"
#include "vr/interaction_game.hpp"
#include "vr/satellite_designator.hpp"
#include "vr/script_api.hpp"
#include "vr/vec_math.hpp"
#include "vr/weapons.hpp"

namespace mc2vr::support_slot {

namespace {

using namespace game;
using body_slot::kPalm;
using body_slot::link_parent;
using body_slot::link_to;
using interaction::kHands;
using math::Vec3;

constexpr float kReach = 0.20f;     // m, palm to the slot's hardpoint
constexpr int kPriority = 15;       // as the secondary slot's (between a slot draw, 20, and a ground gun, 10)
constexpr int kClaimPriority = 10;  // the use button's claim (as the secondary slot's)

const uint32_t kSlotHardpoint = bone_name_hash("HP_VR_Support");
const uint32_t kDisplayTemplateName = bone_name_hash("MC2VR Slot Display");

uint8_t *find(uintptr_t store, uint32_t handle)
{
    return ComponentStore_FindData(reinterpret_cast<const void *>(store), handle);
}

// What the slot shows for an entry: resolved directly from the designator
// template's own stock ModelName (g_Rel_ObjectModel).
struct Display {
    char designator[48] = "";  // the designator template's name (Airstrike.EquipDesignator's argument)
    uint32_t model = 0;        // the designator template's ModelName hash (0: none / unresolved)
    bool placeholder = false;  // shown and cycled, never activated in VR
};

Display resolve_display(const char *designator)
{
    Display d;
    snprintf(d.designator, sizeof d.designator, "%s", designator != nullptr ? designator : "");
    if (d.designator[0] == 0) return d;
    const uint32_t des_tmpl = Template_FindByNameHash(bone_name_hash(d.designator));
    if (des_tmpl == 0) {
        MC2VR_LOG("support: ERROR designator \"%s\" names no template: not offered", d.designator);
        return d;
    }
    d.model = Object_GetModelHash(des_tmpl);
    if (d.model == 0) {
        MC2VR_LOG("support: ERROR designator \"%s\" (template %08X) has no ModelName: not offered", d.designator,
                  des_tmpl);
        return d;
    }
    return d;
}

enum Kind : uint16_t {
    kSlot = 1,      // interactable: the slot (its display)
    kDisplayHold,   // hold: the display in the hand (id: the entry, 1-based): refused or placeholder
    kDesignator,    // hold: the designator in the hand (id: the weapon)
    kCycle,         // claim (use): the next entry
};

// The menu's list as MrxVrSupport published it.
struct StoredEntry {
    char name[96] = "", icon[64] = "", designator[48] = "", reason[64] = "";
    Display display;  // resolved from designator
    bool operator==(const StoredEntry &o) const
    {
        return std::strcmp(name, o.name) == 0 && std::strcmp(icon, o.icon) == 0 &&
               std::strcmp(designator, o.designator) == 0 && std::strcmp(reason, o.reason) == 0;
    }
};
// The entry's display, null for none.
const Display *display_of(const StoredEntry &e) { return e.display.model != 0 ? &e.display : nullptr; }

StoredEntry g_list[kMaxEntries];
int g_count = 0;
bool g_list_known = false;

void copy(char *dst, size_t n, const char *src) { snprintf(dst, n, "%s", src != nullptr ? src : ""); }

// Why an entry cannot be activated from the slot based on the list & template
// alone ("" = CanTrigger allows it and VR supports its designator).
const char *list_refusal(const StoredEntry &e)
{
    const Display *d = display_of(e);
    if (d == nullptr) return "no designator";
    if (d->placeholder) return "satellite not in VR yet";
    return e.reason;
}

// The menu's reasons for a prompt (the status icons' names; a denial
// condition as given).
const char *reason_text(const char *r)
{
    if (std::strcmp(r, "fuel") == 0) return "not enough fuel";
    if (std::strcmp(r, "cash") == 0) return "not enough cash";
    if (std::strcmp(r, "zero") == 0) return "none left";
    if (std::strcmp(r, "disabled") == 0) return "disabled here";
    if (std::strcmp(r, "refused") == 0) return "not now";
    return r;
}

int weapon_class(uint32_t weapon)
{
    const auto *rw = reinterpret_cast<const RuntimeWeapon *>(find(g_Store_RuntimeWeapon, weapon));
    return rw != nullptr ? static_cast<int>(game::weapon_class(*rw)) : -1;
}

uint32_t fnv1a_str(uint32_t h, const char *s)
{
    for (; *s != '\0'; s++) {
        h ^= static_cast<uint8_t>(*s);
        h *= 16777619u;
    }
    return h;
}

// Synchronous status reported by MrxVrSupport.Activate via Vr.SupportActivated
// while script_api::call_module is on the stack.
struct ActivationReply {
    bool received = false;
    int hand = -1;
    bool script_ok = false;
    char reason[64] = "";
};
ActivationReply *g_active_reply = nullptr;

class Provider final : public interaction::Provider {
public:
    Provider() : interaction::Provider("support") {}

    bool serves(uint32_t situation) const override { return situation == interaction::kSituationOnFoot; }

    void update(const interaction::Frame &f, interaction::Publisher &out) override
    {
        if (!f.active) {
            if (human_ != 0) {
                read(human_);
                if (hand_ >= 0) {
                    if (satellite_designator::active()) satellite_designator::request_cancel();
                    let_go(f, "hands inactive");
                }
            }
            remove_display("hands inactive");
            clear_hold_state();
            sync_hud(0);
            return;
        }
        if (human_ != 0 && human_ != f.character) {
            remove_display("character changed");
            clear_hold_state();
            warned_hardpoint_ = false;
        }
        human_ = f.character;
        read(human_);
        const bool avail = available(f);
        const bool equip = avail && reimpl::Inventory_CanEquipTemporaryWeapon(human_);
        follow_designator(f);
        note_state(f, avail, equip);

        if (hand_ >= 0 && des_.weapon == 0 && !avail) {
            MC2VR_LOG("support: the %s hand's support item goes: support isn't available (%s) | frame %llu",
                      interaction::hand_name(hand_), unavailable_why(f), (unsigned long long)f.number);
            clear_hold_state();
        }

        // If the player is holding a display whose list-level refusal just
        // cleared on a periodic refresh, activate it once now.
        if (hand_ >= 0 && des_.weapon == 0 && retry_on_clear_ && equip && effective_refusal(selected())[0] == 0) {
            retry_on_clear_ = false;
            activate_now(f);
        }

        // The support item in a hand: the designator, else the display.
        if (hand_ >= 0) {
            const int h = hand_;
            if (des_.weapon != 0) {
                const bool live = des_.projectile != 0;
                out.hold(h, kDesignator, des_.weapon);
                if (!live && !satellite_designator::active())
                    body_slot::claim_use(out, h, kCycle, des_.weapon, kClaimPriority);
                if (weapon_class(des_.weapon) == static_cast<int>(WeaponClass::kThrown))
                    thrower_.aim(f, out, h, des_.weapon, live ? des_.projectile : des_.weapon);
            } else {
                out.hold(h, kDisplayHold, (uint32_t)sel_ + 1);
                body_slot::claim_use(out, h, kCycle, (uint32_t)sel_ + 1, kClaimPriority);
            }
        }

        // The display: the selection's designator while support is available
        // and none is out, on the slot or in the hand holding the item.
        const Display *d = avail ? display_of(selected()) : nullptr;
        if (d != nullptr && des_.weapon == 0) show_display(d, hand_ >= 0 ? kPalm[hand_] : kSlotHardpoint);
        else remove_display(!avail         ? "support unavailable"
                            : d == nullptr ? "the selection has no designator"
                                           : "a designator is out");

        sync_hud(0);

        // The slot, at its hardpoint, while support is available, the
        // designator could be equipped now, and nothing is out or held.
        if (!equip || des_.weapon != 0 || hand_ >= 0) return;
        alignas(16) float m[16];
        if (Object_GetHardpointWorldMatrix(human_, kSlotHardpoint, m) < 1) {
            if (!warned_hardpoint_) {
                warned_hardpoint_ = true;
                MC2VR_LOG("support: ERROR the character %08X has no HP_VR_Support (%08X): no slot (rigs/player_gear "
                          "in every player model?)",
                          human_, kSlotHardpoint);
            }
            return;
        }
        out.add(body_slot::slot_item(f, kSlot, slot_target(), kPriority, math::load3(m + 12), kReach));
    }

    // The hand takes the support item: calls the selection up synchronously
    // (unless it's refused/placeholder, in which case the hand holds the
    // display so the player can inspect or cycle).
    void activate(const interaction::Frame &f, int hand, const interaction::Interactable &it) override
    {
        if (it.kind != kSlot) return;
        hand_ = hand;
        activate_reason_[0] = 0;
        retry_on_clear_ = false;
        const StoredEntry &e = selected();
        const char *ref = list_refusal(e);
        MC2VR_LOG("support: %s hand took the support item: %s (entry %d of %d, %s%s%s) | frame %llu",
                  interaction::hand_name(hand), e.name, sel_ + 1, g_count, e.designator, ref[0] != 0 ? ", refused: " : "",
                  ref, (unsigned long long)f.number);
        if (ref[0] == 0 && reimpl::Inventory_CanEquipTemporaryWeapon(human_)) activate_now(f);
        sync_hud(0);
    }

    void release(const interaction::Frame &f, int hand, const interaction::Hold &hold) override
    {
        if ((hold.kind != kDisplayHold && hold.kind != kDesignator) || hand_ != hand) return;
        if (satellite_designator::active()) {
            satellite_designator::request_cancel();
        }
        let_go(f, "released");
        clear_hold_state();
        sync_hud(0);
        MC2VR_LOG("support: %s hand let go of the support item | frame %llu", interaction::hand_name(hand),
                  (unsigned long long)f.number);
    }

    // The trigger is the designator's own (hand_use: thrown, gun, trigger); on
    // the display it does nothing.
    bool hold_update(const interaction::Frame &f, int hand, const interaction::Hold &hold,
                     const interaction::HandInput &in) override
    {
        if (hold.kind != kDesignator || hand_ != hand || des_.weapon != hold.id || !f.active) return false;
        const hand_use::Use u = hand_use::use(f, hand, human_, des_, in, thrower_);
        if (u == hand_use::Use::kPulled) {
            // Hide the thrown designator weapon while its spawned projectile
            // sits in the palm so the two don't overlap visually (the
            // secondary slot returns its weapon to the hip dock instead).
            if (uint8_t *inst = Object_GetSceneInstance(des_.weapon))
                *reinterpret_cast<uint16_t *>(inst + kInstanceFlags) |= 1;
            read(human_);
            sync_hud(0);
        } else if (u == hand_use::Use::kDetonated) {
            read(human_);
            sync_hud(0);
        }
        return u == hand_use::Use::kPulled || u == hand_use::Use::kThrown || u == hand_use::Use::kDetonated;
    }

    // The holding hand's use button: instant cancel (free) and synchronous
    // activation of the next entry with a designator into the same hand.
    bool press(const interaction::Frame &f, const interaction::Claim &c) override
    {
        if (c.kind != kCycle || human_ == 0 || c.hand != hand_) return false;
        if (des_.projectile != 0) {
            MC2VR_LOG("support: next refused: a projectile is live | frame %llu", (unsigned long long)f.number);
            return false;
        }
        if (des_.weapon != 0) {
            if (!hand_use::remove_designator(f, human_, des_.weapon, "next")) return false;
            designator_held_ = false;
            read(human_);
        }
        const int was = sel_;
        next_entry();
        activate_reason_[0] = 0;
        retry_on_clear_ = false;
        const StoredEntry &e = selected();
        const char *ref = list_refusal(e);
        MC2VR_LOG("support: %s hand cycles to %s (entry %d of %d, was %d; %s%s%s) | frame %llu",
                  interaction::hand_name(c.hand), e.name, sel_ + 1, g_count, was + 1, e.designator,
                  ref[0] != 0 ? ", refused: " : "", ref, (unsigned long long)f.number);
        if (ref[0] == 0 && reimpl::Inventory_CanEquipTemporaryWeapon(human_)) activate_now(f);
        sync_hud(sel_ != was ? 1 : 0);
        return true;
    }

    const char *describe(interaction::Text what, uint16_t kind, uint32_t id, char *buf, size_t n) const override
    {
        switch (what) {
        case interaction::Text::kKind:
            return kind == kSlot          ? "support slot"
                   : kind == kDisplayHold ? "support display"
                   : kind == kDesignator  ? "designator"
                   : kind == kCycle       ? "next"
                                          : "?";
        case interaction::Text::kPrompt: return prompt_text(kind, id, buf, n);
        case interaction::Text::kHand: return nullptr;
        }
        return nullptr;
    }

    // The list changed: the selection follows its entry by name, else stays
    // at its place (clamped); one without a designator moves on. If the held
    // display's list refusal just cleared, arm one retry (never loops when
    // activate_reason_ holds an equip/recruit refusal).
    void on_list_changed(bool was_refused)
    {
        if (g_count == 0) {
            sel_ = 0;
            sel_name_[0] = 0;
            activate_reason_[0] = 0;
            retry_on_clear_ = false;
            return;
        }
        int found = -1;
        for (int i = 0; i < g_count && sel_name_[0] != 0; i++) {
            if (std::strcmp(g_list[i].name, sel_name_) == 0) {
                found = i;
                break;
            }
        }
        const int old_sel = sel_;
        sel_ = found >= 0 ? found : sel_ < g_count ? sel_ : g_count - 1;
        if (sel_ < 0) sel_ = 0;
        if (display_of(g_list[sel_]) == nullptr) next_entry();
        const bool same_entry = found >= 0 && sel_ == found;
        copy(sel_name_, sizeof sel_name_, g_list[sel_].name);
        if (!same_entry && sel_ != old_sel) activate_reason_[0] = 0;
        if (hand_ >= 0 && des_.weapon == 0 && was_refused && list_refusal(g_list[sel_])[0] == 0 &&
            activate_reason_[0] == 0) {
            retry_on_clear_ = true;
        }
    }

    void reset_world()
    {
        display_ = 0;
        display_model_ = 0;
        failed_model_ = 0;
        warned_hardpoint_ = false;
        warned_template_ = false;
        human_ = 0;
        des_ = weapons::Held{};
        des_hand_ = -1;
        sel_ = 0;
        sel_name_[0] = 0;
        snap_ = Snapshot{};
        hud_visible_ = false;
        hud_sel_ = -1;
        hud_reason_hash_ = 0;
        clear_hold_state();
    }

    bool current_list_refused() const { return sel_ >= 0 && sel_ < g_count && list_refusal(g_list[sel_])[0] != 0; }
    int held_hand() const { return hand_; }
    bool has_live_projectile() const { return hand_ >= 0 && des_.weapon != 0 && des_.projectile != 0; }

private:
    void clear_hold_state()
    {
        hand_ = -1;
        designator_held_ = false;
        activate_reason_[0] = 0;
        retry_on_clear_ = false;
    }

    const StoredEntry &selected() const
    {
        static const StoredEntry kNone;
        return sel_ >= 0 && sel_ < g_count ? g_list[sel_] : kNone;
    }

    // The refusal shown for the currently selected entry: list-level refusal
    // (CanTrigger / placeholder / no designator), else an activation refusal
    // recorded on the current hold (separate from g_list so a Refresh cannot
    // overwrite it and trigger a retry loop).
    const char *effective_refusal(const StoredEntry &e) const
    {
        const char *r = list_refusal(e);
        if (r[0] != 0) return r;
        if (hand_ >= 0 && activate_reason_[0] != 0) return activate_reason_;
        return "";
    }

    // The next entry after the selection that has a designator to show
    // (usable or refused), wrapping; the selection stays if there's none.
    void next_entry()
    {
        for (int k = 1; k <= g_count; k++) {
            const int i = (sel_ + k) % g_count;
            if (display_of(g_list[i]) != nullptr) {
                sel_ = i;
                break;
            }
        }
        if (sel_ >= 0 && sel_ < g_count) copy(sel_name_, sizeof sel_name_, g_list[sel_].name);
    }

    // Synchronous activation of the selection for the holding hand:
    // weapons::expect_temporary is scoped strictly to the call, and
    // MrxVrSupport.Activate runs immediately (bDeferrable = 0) so the
    // designator is in the hand before this function returns.
    void activate_now(const interaction::Frame &f)
    {
        const StoredEntry &e = selected();
        const int hand = hand_;
        ActivationReply reply{};
        g_active_reply = &reply;
        weapons::expect_temporary(human_, hand);
        const float args[2] = {(float)(sel_ + 1), (float)hand};
        const bool called = script_api::call_module("MrxVrSupport", "Activate", args, 2);
        weapons::expect_temporary(human_, -1);
        g_active_reply = nullptr;

        if (!called) {
            copy(activate_reason_, sizeof activate_reason_, "activation failed");
            MC2VR_LOG("support: %s hand's %s: MrxVrSupport.Activate could not be called | frame %llu",
                      interaction::hand_name(hand), e.name, (unsigned long long)f.number);
            return;
        }

        // The designator's equip (if any) ran synchronously inside Activate, so
        // the hand record tells us authoritatively whether it commenced (the
        // script's result alone cannot: nil is both a refused equip and a
        // support that discards its return value, MrxSupportTransit).
        read(human_);
        const bool ok = des_.weapon != 0 && des_hand_ == hand;
        const char *reason = ok                          ? ""
                             : !reply.received           ? "no script reply"
                             : !reply.script_ok          ? reply.reason
                                                         : "no designator equipped";
        MC2VR_LOG("support: %s hand activated %s (entry %d of %d, %s): %s%s%s (script: %s%s%s) | frame %llu",
                  interaction::hand_name(hand), e.name, sel_ + 1, g_count, e.designator, ok ? "commenced" : "refused",
                  ok ? "" : ": ", reason, reply.script_ok ? "ok" : "refused",
                  reply.script_ok || reply.reason[0] == 0 ? "" : ", ", reply.script_ok ? "" : reply.reason,
                  (unsigned long long)f.number);
        if (ok) {
            activate_reason_[0] = 0;
            designator_held_ = true;
            remove_display("designator equipped");
        } else {
            copy(activate_reason_, sizeof activate_reason_, reason[0] != 0 ? reason : "refused");
        }
    }

    // The designator: the hand record's support item, in either hand.
    void read(uint32_t human)
    {
        des_ = weapons::Held{};
        des_hand_ = -1;
        for (int h = 0; h < kHands; h++) {
            const weapons::Held x = weapons::held(human, h);
            if (x.source != weapons::Source::kSupport) continue;
            des_ = x;
            des_hand_ = h;
            break;
        }
    }

    // Support is in play: the engine lets the support menu's opener reach
    // the controls (kActionSupport: the D-pad up through the player's modes,
    // as ControllerPlayer_UpdateOnFoot reads it), the inventory isn't locked
    // (Lua DisableWeapons: the HQ interior, scripted scenes) and the list
    // has entries.
    bool available(const interaction::Frame &f) const
    {
        const uint8_t *inv = find(g_Store_RuntimeInventory, human_);
        return (f.enabled & interaction::kActionSupport) && inv != nullptr &&
               (inv[runtime_inventory::kFlags] & 8) == 0 && g_list_known && g_count > 0;
    }
    const char *unavailable_why(const interaction::Frame &f) const
    {
        const uint8_t *inv = find(g_Store_RuntimeInventory, human_);
        if (!(f.enabled & interaction::kActionSupport)) return "the game disables the support menu's opener";
        if (inv == nullptr || (inv[runtime_inventory::kFlags] & 8)) return "the inventory is locked (weapons disabled)";
        return !g_list_known ? "no list published" : "the list is empty";
    }

    // The hold follows the hand record: a designator held is that hand's
    // support item (one from the stock menu or a load is in the right hand,
    // the equip's default); one gone that we didn't remove (thrown,
    // completed, removed by the engine) ends the hold.
    void follow_designator(const interaction::Frame &f)
    {
        if (des_.weapon != 0) {
            if (hand_ != des_hand_ || !designator_held_) {
                const RuntimeWeapon *rw = reinterpret_cast<const RuntimeWeapon *>(find(g_Store_RuntimeWeapon, des_.weapon));
                MC2VR_LOG("support: the %s hand holds designator %08X (class %d, reserve %d, link parent %08X%s) | "
                          "frame %llu",
                          interaction::hand_name(des_hand_), des_.weapon, weapon_class(des_.weapon),
                          rw != nullptr ? (int)rw->reserve : -1, body_slot::link_parent(human_, des_.weapon),
                          body_slot::hidden(des_.weapon) ? ", hidden" : ", shown", (unsigned long long)f.number);
            }
            hand_ = des_hand_;
            designator_held_ = true;
            return;
        }
        if (designator_held_ && hand_ >= 0) {
            MC2VR_LOG("support: the %s hand's designator is gone (thrown, completed or removed); the hold ends | frame "
                      "%llu",
                      interaction::hand_name(hand_), (unsigned long long)f.number);
            clear_hold_state();
        }
    }

    // Letting go of the support item: the designator by its source
    // (hand_use::release: a live projectile dropped, else instant unequip);
    // the display goes back to the slot.
    void let_go(const interaction::Frame &f, const char *why)
    {
        if (human_ != 0 && des_.weapon != 0 && des_hand_ == hand_)
            hand_use::release(f, hand_, human_, des_, why, thrower_);
        designator_held_ = false;
        read(human_);
    }

    // The display of d linked to the human's hardpoint `parent` (the slot or
    // the holding hand's palm): spawns the single generic MC2VR Slot Display
    // template and sets its model relation to the designator template's own
    // ModelName hash (the LuaJunk_SpawnWithModel recipe).
    void show_display(const Display *d, uint32_t parent)
    {
        if (display_ != 0 && !display_alive()) {
            MC2VR_LOG("support: display %08X is gone (removed by the engine); forgotten", display_);
            display_ = 0;
            display_model_ = 0;
        }
        if (display_ != 0 && display_model_ == d->model) {
            if (link_parent(human_, display_) != parent) link_to(human_, display_, parent);
            return;
        }
        if (display_ != 0) remove_display("the selection changed");
        void *const world = g_World::get();
        const uint32_t slot_tmpl = Template_FindByNameHash(kDisplayTemplateName);
        if (slot_tmpl == 0) {
            if (!warned_template_) {
                warned_template_ = true;
                MC2VR_LOG("support: ERROR template \"MC2VR Slot Display\" (%08X) not found (mc2vr.wad stale?)",
                          kDisplayTemplateName);
            }
            return;
        }
        alignas(16) float m[16];
        if (world == nullptr || Object_GetHardpointWorldMatrix(human_, kSlotHardpoint, m) < 1) return;
        Pose pose{};
        Pose_SetIdentity(&pose, 0);
        math::store3(pose.pos, math::load3(m + 12));
        pose.serial++;
        const uint32_t handle = World_SpawnObject(world, slot_tmpl, &pose, 0);
        if (handle == 0) {
            if (failed_model_ != d->model) {
                failed_model_ = d->model;
                MC2VR_LOG("support: ERROR spawn of MC2VR Slot Display (%08X) for %s (model %08X) failed", slot_tmpl,
                          d->designator, d->model);
            }
            return;
        }
        failed_model_ = 0;
        if (uint8_t *so = find(g_Store_SceneObject, handle)) so[kSceneObjectFlags] |= kSceneObjectDynamic;
        const uint32_t model = d->model;
        Relation_Set(reinterpret_cast<const void *>(g_Rel_ObjectModel), handle, 0, 0, &model);
        link_to(human_, handle, parent);
        display_ = handle;
        display_model_ = Object_GetModelHash(handle);
        MC2VR_LOG("support: display %08X (model %08X%s) for %s (%s, entry %d of %d) on %s", handle, display_model_,
                  display_model_ == 0 ? ": NO MODEL" : "", selected().name, d->designator, sel_ + 1, g_count,
                  parent == kSlotHardpoint ? "HP_VR_Support" : "the holding palm");
    }

    bool display_alive() const
    {
        return display_ != 0 && find(g_Store_SceneObject, display_) != nullptr &&
               Object_GetModelHash(display_) == display_model_;
    }

    void remove_display(const char *why)
    {
        if (display_ == 0) return;
        if (display_alive()) {
            PhysicalLink_DetachChild(display_);
            Object_DestroyPickup(display_);
            MC2VR_LOG("support: display %08X (model %08X) removed (%s)", display_, display_model_, why);
        }
        display_ = 0;
        display_model_ = 0;
    }

    // One line on every change: the selection, the item, the designator.
    void note_state(const interaction::Frame &f, bool avail, bool equip)
    {
        const StoredEntry &e = selected();
        const uint32_t ref_hash = fnv1a_str(2166136261u, effective_refusal(e));
        const Snapshot s{sel_, g_count, des_.weapon, des_hand_, des_.projectile, avail, equip, hand_, ref_hash};
        if (s == snap_) return;
        snap_ = s;
        MC2VR_LOG("support: %s%s | selection %d of %d \"%s\" (designator \"%s\", refused \"%s\") | support item %s | "
                  "designator %08X%s%s | frame %llu",
                  avail ? "available" : unavailable_why(f),
                  avail && !equip ? " (no designator equip now: Inventory_CanEquipTemporaryWeapon)" : "", sel_ + 1,
                  g_count, e.name, e.designator, effective_refusal(e),
                  hand_ < 0 ? "on the slot" : hand_ == interaction::kLeft ? "in the left hand" : "in the right hand",
                  des_.weapon,
                  des_.weapon == 0 ? "" : des_hand_ == interaction::kLeft ? " in the left hand" : " in the right hand",
                  des_.projectile != 0 ? " (projectile live)" : "", (unsigned long long)f.number);
    }

    // The slot's prompt ("Grab <name>"): the selected entry; a refused entry
    // adds why.
    const char *prompt_text(uint16_t kind, uint32_t, char *out, size_t n) const
    {
        if (kind != kSlot) return nullptr;
        const StoredEntry &e = selected();
        const char *why = effective_refusal(e);
        snprintf(out, n, "Grab %s%s%s%s", e.name, why[0] != 0 ? " (" : "",
                 why[0] != 0 ? reason_text(why) : "", why[0] != 0 ? ")" : "");
        return out;
    }

    // Hash of (name, refusal) so any name or refusal-reason change re-sends
    // the belt-slot HUD prompt text (interaction compares (provider, kind, target)).
    uint32_t slot_target() const
    {
        const StoredEntry &e = selected();
        uint32_t h = fnv1a_str(2166136261u, e.name);
        h = fnv1a_str(h ^ 0xffu, effective_refusal(e));
        return h != 0 ? h : 1u;
    }

    struct Snapshot {
        int sel = -2, count = -1;
        uint32_t designator = 0xffffffffu;
        int hand = -2;
        uint32_t projectile = 0;
        bool avail = false, equip = false;
        int item_hand = -2;
        uint32_t ref_hash = 0;
        bool operator==(const Snapshot &o) const
        {
            return sel == o.sel && count == o.count && designator == o.designator && hand == o.hand &&
                   projectile == o.projectile && avail == o.avail && equip == o.equip && item_hand == o.item_hand &&
                   ref_hash == o.ref_hash;
        }
    };

    // Synchronizes the VR Support HUD (MrxGuiHudSupportMenu.SyncVr) on state changes
    // (visibility, selected stock index, VR-specific refusal reason, or scroll).
    // Never called from inside a Lua binding (only from update/activate/release/press/hold_update).
    void sync_hud(int scroll_dir)
    {
        const bool want_visible = hand_ >= 0 && !has_live_projectile() && !satellite_designator::active();
        const int sel_1based = sel_ + 1;
        const StoredEntry &e = selected();
        const Display *d = display_of(e);
        const char *vr_reason = (d != nullptr && d->placeholder) ? "satellite not in VR yet"
                                : activate_reason_[0] != 0        ? activate_reason_
                                                                  : "";
        const uint32_t reason_hash = fnv1a_str(2166136261u, vr_reason);

        if (!want_visible && !hud_visible_) return;
        if (want_visible == hud_visible_ && sel_1based == hud_sel_ && reason_hash == hud_reason_hash_ &&
            scroll_dir == 0) {
            return;
        }

        const script_api::CallArg args[4] = {
            script_api::CallArg::num(want_visible ? 1.0f : 0.0f),
            script_api::CallArg::num((float)sel_1based),
            script_api::CallArg::num((float)scroll_dir),
            script_api::CallArg::str(vr_reason),
        };
        const bool called = script_api::call_module("MrxGuiHudSupportMenu", "SyncVr", args, 4, false);
        if (called || !want_visible) {
            hud_visible_ = want_visible;
            hud_sel_ = sel_1based;
            hud_reason_hash_ = reason_hash;
        }
    }

    uint32_t human_ = 0;
    int hand_ = -1;                 // the hand holding the support item, -1 = none (on the slot)
    bool designator_held_ = false;  // its designator was in that hand (its going ends the hold)
    char activate_reason_[64] = ""; // refusal from Activate itself (separate from g_list[sel_].reason)
    bool retry_on_clear_ = false;   // held display's list refusal cleared -> try Activate once
    int sel_ = 0;                   // the selection: an index into g_list
    char sel_name_[96] = "";        // and its entry's name (followed across list changes)
    weapons::Held des_;             // the designator (the hand record's support item)
    int des_hand_ = -1;             // and the hand holding it
    Snapshot snap_;
    bool hud_visible_ = false;      // last synced MrxGuiHudSupportMenu.SyncVr state
    int hud_sel_ = -1;
    uint32_t hud_reason_hash_ = 0;
    uint32_t display_ = 0, display_model_ = 0, failed_model_ = 0;
    bool warned_hardpoint_ = false, warned_template_ = false;
    body_slot::Thrower thrower_{"support"};
};

Provider g_provider;

} // namespace

interaction::Provider &interaction_provider() { return g_provider; }

int held_hand() { return g_provider.held_hand(); }
bool has_live_projectile() { return g_provider.has_live_projectile(); }

void on_list(const Entry *entries, int n)
{
    if (n < 0) n = 0;
    if (n > kMaxEntries) n = kMaxEntries;
    StoredEntry list[kMaxEntries];
    for (int i = 0; i < n; i++) {
        copy(list[i].name, sizeof list[i].name, entries[i].name);
        copy(list[i].icon, sizeof list[i].icon, entries[i].icon);
        copy(list[i].designator, sizeof list[i].designator, entries[i].designator);
        copy(list[i].reason, sizeof list[i].reason, entries[i].reason);
    }
    bool same = g_list_known && n == g_count;
    for (int i = 0; same && i < n; i++) same = list[i] == g_list[i];
    if (same) return;
    const bool was_refused = g_provider.current_list_refused();
    for (int i = 0; i < n; i++) list[i].display = resolve_display(list[i].designator);
    for (int i = 0; i < n; i++) g_list[i] = list[i];
    g_count = n;
    g_list_known = true;
    g_provider.on_list_changed(was_refused);
    char text[640];
    size_t len = 0;
    text[0] = 0;
    for (int i = 0; i < n && len < sizeof text; i++) {
        const int m = snprintf(text + len, sizeof text - len, "%s%d \"%s\" (%s%s%s)", i > 0 ? "; " : "", i + 1,
                               list[i].name, list[i].designator[0] != 0 ? list[i].designator : "no designator",
                               list[i].reason[0] != 0 ? ", " : "", list[i].reason);
        if (m > 0) len += (size_t)m;
    }
    MC2VR_LOG("support: list of %d: %s", n, n > 0 ? text : "empty");
}

void on_activated(int hand, bool ok, const char *reason)
{
    if (g_active_reply == nullptr) return;
    g_active_reply->received = true;
    g_active_reply->hand = hand;
    g_active_reply->script_ok = ok;
    copy(g_active_reply->reason, sizeof g_active_reply->reason, reason);
}

void on_world_reset()
{
    g_count = 0;
    g_list_known = false;
    g_provider.reset_world();
}

} // namespace mc2vr::support_slot
