// The support slot — see support_slot.hpp and docs/support_slot.md. Links,
// poses and the by-hand throw are the body slots' (body_slot.hpp).

#include "vr/support_slot.hpp"

#include <cstdio>
#include <cstring>

#include "game/animation.hpp"
#include "game/objects.hpp"
#include "game/weapons.hpp"
#include "hooks/vr_components.hpp"
#include "log.hpp"
#include "reimpl/weapons/inventory_draw.hpp"
#include "vr/body_slot.hpp"
#include "vr/hand_use.hpp"
#include "vr/interaction.hpp"
#include "vr/interaction_game.hpp"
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

// What the slot shows for an entry: the VrSlotDisplay row of the designator
// template its activation would equip (the template found by name, as
// Airstrike.EquipDesignator finds it), its DisplayTemplate found the same
// way. Resolved when the list is published.
struct Display {
    char designator[48] = "";  // the designator template's name (Airstrike.EquipDesignator's argument)
    uint32_t tmpl = 0;         // the display template (0: none: no designator, or no VrSlotDisplay row)
    bool placeholder = false;  // shown, never activated in VR (the satellite view isn't VR yet)
};

Display resolve_display(const char *designator)
{
    Display d;
    snprintf(d.designator, sizeof d.designator, "%s", designator != nullptr ? designator : "");
    if (d.designator[0] == 0) return d;
    const uint32_t des_tmpl = FUN_00672eb0(bone_name_hash(d.designator));
    const auto *row = des_tmpl != 0 ? hooks::vr_components::find<vr_components::VrSlotDisplay>(des_tmpl) : nullptr;
    if (row == nullptr || row->display_template == 0) {
        MC2VR_LOG("support: ERROR designator \"%s\" (template %08X) has no VrSlotDisplay row: not offered",
                  d.designator, des_tmpl);
        return d;
    }
    d.tmpl = FUN_00672eb0(row->display_template);
    d.placeholder = row->placeholder != 0;
    if (d.tmpl == 0)
        MC2VR_LOG("support: ERROR designator \"%s\": VrSlotDisplay.DisplayTemplate %08X names no template: not offered",
                  d.designator, row->display_template);
    return d;
}

enum Kind : uint16_t {
    kSlot = 1,      // interactable: the slot (its display)
    kDisplayHold,   // hold: the display in the hand (id: the entry, 1-based): waiting or refused
    kDesignator,    // hold: the designator in the hand (id: the weapon)
    kLabel,         // label (the held item's): the entry's name (target: the entry)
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
const Display *display_of(const StoredEntry &e) { return e.display.tmpl != 0 ? &e.display : nullptr; }

StoredEntry g_list[kMaxEntries];
int g_count = 0;
bool g_list_known = false;

void copy(char *dst, size_t n, const char *src) { snprintf(dst, n, "%s", src != nullptr ? src : ""); }

// Why an entry can't be activated from the slot now ("" = it can): the
// menu's refusal (or the script's, until the next list), or what VR can't
// put into a hand.
const char *refusal(const StoredEntry &e)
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

uint8_t *find(uintptr_t store, uint32_t handle)
{
    return ComponentStore_FindData(reinterpret_cast<const void *>(store), handle);
}

int weapon_class(uint32_t weapon)
{
    const auto *rw = reinterpret_cast<const RuntimeWeapon *>(find(g_Store_RuntimeWeapon, weapon));
    return rw != nullptr ? static_cast<int>(game::weapon_class(*rw)) : -1;
}

class Provider final : public interaction::Provider {
public:
    Provider() : interaction::Provider("support") {}

    bool serves(uint32_t situation) const override { return situation == interaction::kSituationOnFoot; }

    void update(const interaction::Frame &f, interaction::Publisher &out) override
    {
        if (!f.active) {
            if (human_ != 0) {
                read(human_);
                if (hand_ >= 0) let_go(f, "hands inactive");
            }
            remove_display("hands inactive");
            hand_ = -1;
            return;
        }
        human_ = f.character;
        read(human_);
        if (drop_next_) {
            // Let go in the frame its activation was sent: the designator
            // that came after is removed (free), not taken.
            if (des_.weapon != 0) {
                hand_use::remove_designator(f, human_, des_.weapon, "let go before it came");
                read(human_);
            }
            drop_next_ = false;
        }
        const bool avail = available(f);
        const bool equip = avail && reimpl::Inventory_CanEquipTemporaryWeapon(human_);
        follow_designator(f);
        note_state(f, avail, equip);

        if (hand_ >= 0 && des_.weapon == 0 && !avail) {
            MC2VR_LOG("support: the %s hand's support item goes: support isn't available (%s) | frame %llu",
                      interaction::hand_name(hand_), unavailable_why(f), (unsigned long long)f.number);
            hand_ = -1;
            tried_ = false;
        }

        // The display in a hand calls its entry up as soon as it can: not
        // refused, the designator equippable, not asked already.
        if (hand_ >= 0 && des_.weapon == 0 && !tried_ && equip && refusal(selected())[0] == 0) activate_entry(f);

        // The support item in a hand: the designator, else the display.
        if (hand_ >= 0) {
            const int h = hand_;
            if (des_.weapon != 0) {
                const bool live = des_.projectile != 0;
                out.hold(h, kDesignator, des_.weapon);
                out.label(h, kLabel, label_target());
                if (!live) body_slot::claim_use(out, h, kCycle, des_.weapon, kClaimPriority);
                if (weapon_class(des_.weapon) == static_cast<int>(WeaponClass::kThrown))
                    thrower_.aim(f, out, h, des_.weapon, live ? des_.projectile : des_.weapon);
            } else {
                out.hold(h, kDisplayHold, (uint32_t)sel_ + 1);
                out.label(h, kLabel, label_target());
                body_slot::claim_use(out, h, kCycle, (uint32_t)sel_ + 1, kClaimPriority);
            }
        }

        // The display: the selection's designator while support is available
        // and none is out, on the slot or in the hand holding the item.
        const Display *d = avail ? display_of(selected()) : nullptr;
        if (d != nullptr && des_.weapon == 0) show_display(d, hand_ >= 0 ? kPalm[hand_] : kSlotHardpoint);
        else remove_display(!avail ? "support unavailable"
                            : d == nullptr ? "the selection has no designator" : "a designator is out");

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
        out.add(body_slot::slot_item(f, kSlot, d != nullptr ? d->tmpl : 0, kPriority, math::load3(m + 12), kReach));
    }

    // The hand takes the support item: the selection is called up at once
    // (this pass's re-gather sends the activation), unless it's refused.
    void activate(const interaction::Frame &f, int hand, const interaction::Interactable &it) override
    {
        if (it.kind != kSlot) return;
        hand_ = hand;
        tried_ = false;
        const StoredEntry &e = selected();
        MC2VR_LOG("support: %s hand took the support item: %s (entry %d of %d, %s%s%s) | frame %llu",
                  interaction::hand_name(hand), e.name, sel_ + 1, g_count, e.designator,
                  refusal(e)[0] != 0 ? ", refused: " : "", refusal(e), (unsigned long long)f.number);
    }

    void release(const interaction::Frame &f, int hand, const interaction::Hold &hold) override
    {
        if ((hold.kind != kDisplayHold && hold.kind != kDesignator) || hand_ != hand) return;
        let_go(f, "released");
        hand_ = -1;
        MC2VR_LOG("support: %s hand let go of the support item | frame %llu", interaction::hand_name(hand),
                  (unsigned long long)f.number);
    }

    // The trigger is the designator's own (hand_use: thrown, gun, the
    // satellite placeholder); on the display it does nothing.
    bool hold_update(const interaction::Frame &f, int hand, const interaction::Hold &hold,
                     const interaction::HandInput &in) override
    {
        if (hold.kind != kDesignator || hand_ != hand || des_.weapon != hold.id || !f.active) return false;
        const hand_use::Use u = hand_use::use(f, hand, human_, des_, in, thrower_);
        return u == hand_use::Use::kPulled || u == hand_use::Use::kThrown;
    }

    // The holding hand's use button: cancel and call up the next entry into
    // the same hand (an unused designator is removed first, free).
    bool press(const interaction::Frame &f, const interaction::Claim &c) override
    {
        if (c.kind != kCycle || human_ == 0 || c.hand != hand_) return false;
        if (des_.projectile != 0 || asked_frame_ == f.number) {
            MC2VR_LOG("support: next refused: %s | frame %llu",
                      des_.projectile != 0 ? "a projectile is live" : "the activation runs this frame",
                      (unsigned long long)f.number);
            return false;
        }
        if (des_.weapon != 0) {
            hand_use::remove_designator(f, human_, des_.weapon, "next");
            designator_held_ = false;
            read(human_);
        }
        const int was = sel_;
        next_entry();
        tried_ = false;
        const StoredEntry &e = selected();
        MC2VR_LOG("support: %s hand cycles to %s (entry %d of %d, was %d; %s%s%s) | frame %llu",
                  interaction::hand_name(c.hand), e.name, sel_ + 1, g_count, was + 1, e.designator,
                  refusal(e)[0] != 0 ? ", refused: " : "", refusal(e), (unsigned long long)f.number);
        return true;
    }

    const char *describe(interaction::Text what, uint16_t kind, uint32_t id, char *buf, size_t n) const override
    {
        switch (what) {
        case interaction::Text::kKind:
            return kind == kSlot           ? "support slot"
                   : kind == kDisplayHold ? "support display"
                   : kind == kDesignator  ? "designator"
                   : kind == kCycle       ? "next"
                                          : "?";
        case interaction::Text::kPrompt: return prompt_text(kind, id, buf, n);
        case interaction::Text::kHand: return nullptr;
        }
        return nullptr;
    }

    // MrxVrSupport.Activate's answer. A refusal (Trigger's checks, or
    // Commence's nil / false) is kept as the entry's reason until the next
    // list says otherwise; the periodic refresh then lets the display try
    // again.
    // The script's answer, inside its call: the designator's equip (if
    // any) has run, so the hand record says whether it commenced (the
    // script's result can't: nil is both a refused equip and a support that
    // discards its result, MrxSupportTransit).
    void on_activated(int hand, bool script_ok, const char *script_reason)
    {
        weapons::expect_temporary(human_, -1);
        const weapons::Held held = human_ != 0 ? weapons::held(human_, hand) : weapons::Held{};
        const bool ok = held.weapon != 0 && held.source == weapons::Source::kSupport;
        const char *reason = ok ? "" : !script_ok ? script_reason : "no designator equipped";
        MC2VR_LOG("support: activation for the %s hand: %s%s%s (script: %s%s%s)", interaction::hand_name(hand),
                  ok ? "commenced" : "refused", ok ? "" : ": ", reason, script_ok ? "ok" : "refused",
                  script_ok || script_reason[0] == 0 ? "" : ", ", script_ok ? "" : script_reason);
        if (ok || hand != hand_) return;
        tried_ = false;
        if (sel_ >= 0 && sel_ < g_count) copy(g_list[sel_].reason, sizeof g_list[sel_].reason, reason[0] ? reason : "refused");
    }

    // The list changed: the selection follows its entry by name, else stays
    // at its place (clamped); one without a designator moves on.
    void on_list_changed()
    {
        if (g_count == 0) {
            sel_ = 0;
            return;
        }
        int found = -1;
        for (int i = 0; i < g_count && sel_name_[0] != 0; i++) {
            if (std::strcmp(g_list[i].name, sel_name_) == 0) {
                found = i;
                break;
            }
        }
        sel_ = found >= 0 ? found : sel_ < g_count ? sel_ : g_count - 1;
        if (sel_ < 0) sel_ = 0;
        if (display_of(g_list[sel_]) == nullptr) next_entry();
        copy(sel_name_, sizeof sel_name_, g_list[sel_].name);
    }

private:
    const StoredEntry &selected() const
    {
        static const StoredEntry kNone;
        return sel_ >= 0 && sel_ < g_count ? g_list[sel_] : kNone;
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

    // The selection for the holding hand: the reimplemented equip is told
    // the hand (weapons::expect_temporary), then MrxVrSupport.Activate
    // (Trigger's checks, TriggerItem without the pull).
    void activate_entry(const interaction::Frame &f)
    {
        const StoredEntry &e = selected();
        tried_ = true;
        asked_frame_ = f.number;
        weapons::expect_temporary(human_, hand_);
        const float args[2] = {(float)(sel_ + 1), (float)hand_};
        if (!script_api::call_module("MrxVrSupport", "Activate", args, 2)) {
            weapons::expect_temporary(human_, -1);
            MC2VR_LOG("support: %s hand's %s: the activation couldn't be sent | frame %llu",
                      interaction::hand_name(hand_), e.name, (unsigned long long)f.number);
            return;
        }
        MC2VR_LOG("support: %s hand activates %s (entry %d of %d, %s) | frame %llu", interaction::hand_name(hand_),
                  e.name, sel_ + 1, g_count, e.designator, (unsigned long long)f.number);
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
            hand_ = -1;
        }
        designator_held_ = false;
    }

    // Letting go of the support item: the designator by its source
    // (hand_use::release: a live projectile dropped, else removed); the
    // display goes back to the slot.
    void let_go(const interaction::Frame &f, const char *why)
    {
        if (human_ != 0 && des_.weapon != 0 && des_hand_ == hand_) hand_use::release(f, hand_, human_, des_, why, thrower_);
        else if (asked_frame_ == f.number) drop_next_ = true;
        designator_held_ = false;
        tried_ = false;
        read(human_);
    }

    // The display of d linked to the human's hardpoint `parent` (the slot or
    // the holding hand's palm).
    void show_display(const Display *d, uint32_t parent)
    {
        if (display_ != 0 && !display_alive()) {
            MC2VR_LOG("support: display %08X is gone (removed by the engine); forgotten", display_);
            display_ = 0;
        }
        if (display_ != 0 && display_tmpl_ == d->tmpl) {
            if (link_parent(human_, display_) != parent) link_to(human_, display_, parent);
            return;
        }
        if (display_ != 0) remove_display("the selection changed");
        void *const world = g_World::get();
        alignas(16) float m[16];
        if (world == nullptr || Object_GetHardpointWorldMatrix(human_, kSlotHardpoint, m) < 1) return;
        Pose pose{};
        Pose_SetIdentity(&pose, 0);
        math::store3(pose.pos, math::load3(m + 12));
        pose.serial++;
        const uint32_t handle = World_SpawnObject(world, d->tmpl, &pose, 0);
        if (handle == 0) {
            if (failed_tmpl_ != d->tmpl) {
                failed_tmpl_ = d->tmpl;
                MC2VR_LOG("support: ERROR spawn of display template %08X (%s) failed (mc2vr.wad stale?)", d->tmpl,
                          d->designator);
            }
            return;
        }
        failed_tmpl_ = 0;
        if (uint8_t *so = find(g_Store_SceneObject, handle)) so[kSceneObjectFlags] |= kSceneObjectDynamic;
        link_to(human_, handle, parent);
        display_ = handle;
        display_tmpl_ = d->tmpl;
        display_model_ = Object_GetModelHash(handle);
        MC2VR_LOG("support: display %08X (template %08X, model %08X%s) for %s (%s, entry %d of %d) on %s", handle,
                  d->tmpl, display_model_, display_model_ == 0 ? ": NO MODEL" : "", selected().name, d->designator,
                  sel_ + 1, g_count, parent == kSlotHardpoint ? "HP_VR_Support" : "the holding palm");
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
            MC2VR_LOG("support: display %08X (template %08X) removed (%s)", display_, display_tmpl_, why);
        }
        display_ = 0;
        display_tmpl_ = 0;
    }

    // One line on every change: the selection, the item, the designator.
    void note_state(const interaction::Frame &f, bool avail, bool equip)
    {
        const StoredEntry &e = selected();
        const Snapshot s{sel_, g_count, des_.weapon, des_hand_, des_.projectile, avail, equip, hand_};
        if (s == snap_) return;
        snap_ = s;
        MC2VR_LOG("support: %s%s | selection %d of %d \"%s\" (designator \"%s\", refused \"%s\") | support item %s | "
                  "designator %08X%s%s | frame %llu",
                  avail ? "available" : unavailable_why(f),
                  avail && !equip ? " (no designator equip now: Inventory_CanEquipTemporaryWeapon)" : "", sel_ + 1,
                  g_count, e.name, e.designator, refusal(e),
                  hand_ < 0 ? "on the slot" : hand_ == interaction::kLeft ? "in the left hand" : "in the right hand",
                  des_.weapon,
                  des_.weapon == 0 ? "" : des_hand_ == interaction::kLeft ? " in the left hand" : " in the right hand",
                  des_.projectile != 0 ? " (projectile live)" : "", (unsigned long long)f.number);
    }

    // The slot's prompt ("Grab <name>") and the held item's label
    // ("<name>"): the selected entry; a refused entry adds why (no other
    // display yet: the in-world GUI will carry it).
    const char *prompt_text(uint16_t kind, uint32_t, char *out, size_t n) const
    {
        if (kind != kSlot && kind != kLabel) return nullptr;
        const StoredEntry &e = selected();
        const char *why = refusal(e);
        snprintf(out, n, "%s%s%s%s%s", kind == kSlot ? "Grab " : "", e.name, why[0] != 0 ? " (" : "",
                 why[0] != 0 ? reason_text(why) : "", why[0] != 0 ? ")" : "");
        return out;
    }

    // The label's target: the entry and whether it's refused, so a cycle or
    // a refusal coming or going re-sends the text.
    uint32_t label_target() const { return (uint32_t)(sel_ + 1) | (refusal(selected())[0] != 0 ? 0x10000u : 0u); }

    struct Snapshot {
        int sel = -2, count = -1;
        uint32_t designator = 0xffffffffu;
        int hand = -2;
        uint32_t projectile = 0;
        bool avail = false, equip = false;
        int item_hand = -2;
        bool operator==(const Snapshot &o) const
        {
            return sel == o.sel && count == o.count && designator == o.designator && hand == o.hand &&
                   projectile == o.projectile && avail == o.avail && equip == o.equip && item_hand == o.item_hand;
        }
    };

    uint32_t human_ = 0;
    int hand_ = -1;                 // the hand holding the support item, -1 = none (on the slot)
    bool designator_held_ = false;  // its designator was in that hand (its going ends the hold)
    bool tried_ = false;            // the held display's activation was sent (not answered with a refusal)
    uint64_t asked_frame_ = ~0ull;  // the frame it was sent (the script runs later in that frame)
    bool drop_next_ = false;        // let go in that frame: the designator coming is removed
    int sel_ = 0;                   // the selection: an index into g_list
    char sel_name_[96] = "";        // and its entry's name (followed across list changes)
    weapons::Held des_;             // the designator (the hand record's support item)
    int des_hand_ = -1;             // and the hand holding it
    Snapshot snap_;
    uint32_t display_ = 0, display_tmpl_ = 0, display_model_ = 0, failed_tmpl_ = 0;
    bool warned_hardpoint_ = false;
    body_slot::Thrower thrower_{"support"};
};

Provider g_provider;

} // namespace

interaction::Provider &interaction_provider() { return g_provider; }

void on_list(const Entry *entries, int n)
{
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
    for (int i = 0; i < n; i++) list[i].display = resolve_display(list[i].designator);
    for (int i = 0; i < n; i++) g_list[i] = list[i];
    g_count = n;
    g_list_known = true;
    g_provider.on_list_changed();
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

void on_activated(int hand, bool ok, const char *reason) { g_provider.on_activated(hand, ok, reason); }

} // namespace mc2vr::support_slot
