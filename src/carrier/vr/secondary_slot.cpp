// The secondary slot — see secondary_slot.hpp and docs/secondary_slot.md. The
// engine reads and calls are secondary_slot_engine.cpp's and the body slots'
// (body_slot.hpp).

#include "vr/secondary_slot.hpp"

#include <cstdio>

#include "game/weapons.hpp"
#include "log.hpp"
#include "vr/body_slot.hpp"
#include "vr/hand_use.hpp"
#include "vr/secondary_slot_engine.hpp"
#include "vr/interaction.hpp"
#include "vr/interaction_game.hpp"
#include "vr/vec_math.hpp"
#include "vr/weapons.hpp"

namespace mc2vr::secondary_slot {

namespace {

using namespace engine;
using game::WeaponClass;
using interaction::kHands;
using math::Vec3;
using body_slot::hidden;
using body_slot::kPalm;
using body_slot::link_parent;
using body_slot::link_to;
using body_slot::pose_of;

constexpr float kReach = 0.20f;     // m, palm to the item's origin
constexpr int kPriority = 15;       // between a slot draw (20) and a ground gun (10)
constexpr int kClaimPriority = 10;  // the holding hand's use button (as the support slot's)

enum Kind : uint16_t {
    kDocked = 1,  // interactable: the docked secondary; prompt: grab it
    kHeld,        // hold: a secondary in the hand (or its projectile)
    kLabel,       // label (the held item's): its name tag
    kCycle,       // claim (use): the next secondary
};

// What a hand holds of the slot's: the hand record's secondary (read).
struct HandHold {
    uint32_t item = 0;  // the secondary (the hold's id); 0 = none
    bool live = false;  // its projectile is in the hand (inv +0x1c on this palm): cooking
    bool operator==(const HandHold &o) const { return item == o.item && live == o.live; }
};

const char *hand_name(int h) { return interaction::hand_name(h); }

// The engine state the slot reads each pass.
struct State {
    Item items[kMaxOwned];
    int n = 0;
    Selection sel{};
    HandHold hold[kHands];

    const Item *item(uint32_t weapon) const
    {
        for (int i = 0; i < n; i++) {
            if (weapon != 0 && items[i].weapon == weapon) return &items[i];
        }
        return nullptr;
    }
    bool held(uint32_t weapon) const
    {
        for (const HandHold &hh : hold) {
            if (weapon != 0 && hh.item == weapon) return true;
        }
        return false;
    }
};

class Provider final : public interaction::Provider {
public:
    Provider() : interaction::Provider("secondary") {}

    bool serves(uint32_t situation) const override { return situation == interaction::kSituationOnFoot; }

    void update(const interaction::Frame &f, interaction::Publisher &out) override
    {
        if (!f.active) {
            // Not taking part: a held item is re-placed, a live projectile
            // is dropped (the engine's speed < 0 release).
            if (human_ != 0) {
                read(human_);
                for (int h = 0; h < kHands; h++) let_go(f, h, "hands inactive");
            }
            return;
        }
        human_ = f.character;
        read(human_);
        if (upkeep(f)) read(human_);
        note_state(f);

        for (int h = 0; h < kHands; h++) {
            const HandHold &hh = st_.hold[h];
            if (hh.item == 0) continue;
            out.hold(h, kHeld, hh.item);
            out.label(h, kLabel, hh.item);
            // That hand's use button cycles the secondaries while it holds one.
            body_slot::claim_use(out, h, kCycle, hh.item, kClaimPriority);
            // The aim indicator: where the throw would go now.
            if (of_class(hh.item, WeaponClass::kThrown))
                thrower_.aim(f, out, h, hh.item, hh.live ? st_.sel.projectile : hh.item);
        }

        // The docked secondary (the dock rule docks only the selected,
        // available one), on its dock, at its world pose; not while a hand
        // holds it (its projectile cooking, the item back on the dock).
        const Item *it = st_.item(st_.sel.selected);
        if (it == nullptr || it->dock == 0 || it->parent != it->dock || hidden(it->weapon) || st_.held(it->weapon))
            return;
        Vec3 pos;
        if (!pose_of(it->weapon, &pos)) return;
        interaction::Interactable x = body_slot::slot_item(f, kDocked, it->weapon, kPriority, pos, kReach);
        out.add(x);
    }

    void activate(const interaction::Frame &f, int hand, const interaction::Interactable &it) override
    {
        if (it.kind != kDocked || st_.item(it.id) == nullptr) return;
        link_to(f.character, it.id, kPalm[hand]);
        weapons::take_in_hand(f.character, it.id, hand, weapons::Source::kSecondary);
        MC2VR_LOG("secondary: %s hand took %08X (name %08X, class %d, reserve %d) from its dock (palm %08X, %.3f m away) | "
                  "frame %llu",
                  hand_name(hand), it.id, display_name(it.id), weapon_class(it.id), reserve(it.id), kPalm[hand],
                  it.hand[hand].dist, (unsigned long long)f.number);
    }

    void release(const interaction::Frame &f, int hand, const interaction::Hold &hold) override
    {
        if (hold.kind != kHeld) return;
        let_go(f, hand, "released");
    }

    bool hold_update(const interaction::Frame &f, int hand, const interaction::Hold &hold,
                     const interaction::HandInput &in) override
    {
        const HandHold hh = st_.hold[hand];
        if (hold.kind != kHeld || hh.item != hold.id || !f.active) return false;
        const int before = of_class(hh.item, WeaponClass::kTrigger) ? targets(human_, hh.item) : 0;
        switch (hand_use::use(f, hand, human_, held_of(hand), in, thrower_)) {
        case hand_use::Use::kPulled:
            // The item goes back by the dock rule (in the slot while it has
            // ammo); the hand holds its projectile.
            MC2VR_LOG("secondary: %08X reserve now %d | frame %llu", hh.item, reserve(hh.item), (unsigned long long)f.number);
            place(human_, hh.item, "its projectile is in the hand");
            return true;
        case hand_use::Use::kThrown: {
            const Selection sel = selection(human_);
            MC2VR_LOG("secondary: after the throw: rw +0x20 %08X, selected %08X, reserve %d | frame %llu",
                      last_projectile(hh.item), sel.selected, reserve(hh.item), (unsigned long long)f.number);
            return true;
        }
        case hand_use::Use::kDetonated:
            MC2VR_LOG("secondary: %s hand fired detonator %08X at %d target(s); link flags now %02X | trigger event "
                      "queued (TriggerEventQueue_Post); the next WeaponSystem_FrameUpdate fires them | frame %llu",
                      hand_name(hand), hh.item, before, link_flags(human_, hh.item), (unsigned long long)f.number);
            return false;
        default: return false;
        }
    }

    bool press(const interaction::Frame &f, const interaction::Claim &c) override
    {
        if (c.kind != kCycle || human_ == 0) return false;
        for (int h = 0; h < kHands; h++) {
            if (!st_.hold[h].live) continue;
            MC2VR_LOG("secondary: cycle refused: the %s hand holds %08X's live projectile %08X | frame %llu", hand_name(h),
                      st_.hold[h].item, st_.sel.projectile, (unsigned long long)f.number);
            return false;
        }
        uint32_t from = 0, to = 0;
        if (!cycle(human_, "use", &from, &to) || to == from) return false;
        // A hand holding the old selection takes the new one (the switch
        // re-placed both: the old one out of the slot, the new one into it).
        bool changed = false;
        for (int h = 0; h < kHands; h++) {
            if (st_.hold[h].item != from) continue;
            changed = true;
            if (to == 0 || !available(human_, to)) {
                weapons::let_go(human_, from);
                continue;
            }
            link_to(human_, to, kPalm[h]);
            weapons::take_in_hand(human_, to, h, weapons::Source::kSecondary);
            MC2VR_LOG("secondary: %s hand now holds %08X (the new selection) | frame %llu", hand_name(h), to,
                      (unsigned long long)f.number);
        }
        return changed;
    }

    const char *describe(interaction::Text what, uint16_t kind, uint32_t id, char *buf, size_t n) const override
    {
        switch (what) {
        case interaction::Text::kKind:
            return kind == kDocked ? "secondary" : kind == kHeld ? "held secondary" : kind == kCycle ? "cycle" : "?";
        case interaction::Text::kPrompt: return prompt_text(kind, id, buf, n);
        case interaction::Text::kHand: return nullptr;
        }
        return nullptr;
    }

private:
    // The engine state: the owned secondaries, the selection, and what each
    // hand holds of the slot's (the hand record's secondary, with its
    // projectile while it cooks).
    void read(uint32_t human)
    {
        st_.n = secondaries(human, st_.items, kMaxOwned);
        st_.sel = selection(human);
        for (int h = 0; h < kHands; h++) {
            const weapons::Held x = weapons::held(human, h);
            HandHold hh;
            if (x.source == weapons::Source::kSecondary) {
                hh.item = x.weapon;
                hh.live = x.projectile != 0;
            }
            st_.hold[h] = hh;
        }
    }

    weapons::Held held_of(int h) const
    {
        weapons::Held x;
        x.weapon = st_.hold[h].item;
        x.source = weapons::Source::kSecondary;
        x.projectile = st_.hold[h].live ? st_.sel.projectile : 0;
        return x;
    }

    // The selection upkeep: the slot offers the selection only while it's
    // available. Acts on a change of (selection, its availability, the set
    // of available secondaries), once nothing stands in the way:
    //   - a hand holds the selection: the hand decides (the let-go re-places);
    //   - unavailable while a weapon is busy, a projectile is in hand or the
    //     inventory is locked: wait (the throw, a reload, a script; retried
    //     each frame, then the stock switch isn't refused);
    //   - available: placed (docked if it isn't);
    //   - unavailable: the slot's cycle (the stock switch, which also
    //     destroys a fired detonator); landing on nothing available, the
    //     selection is placed out of the slot, and the latch holds until an
    //     availability changes (a pickup, a C4 thrown).
    // True if it changed the engine's state.
    bool upkeep(const interaction::Frame &f)
    {
        const uint32_t s = st_.sel.selected;
        const Item *it = st_.item(s);
        const bool avail = it != nullptr && it->available;
        const Key k{s, avail, available_set()};
        if (k == upkeep_ || st_.held(s)) return false;
        if (!avail && (st_.sel.busy != 0 || st_.sel.projectile != 0 || st_.sel.locked)) return false;
        upkeep_ = k;
        if (avail) {
            if (it->dock != 0) return false;
            place(human_, s, "the selection is available");
            return true;
        }
        if (st_.n == 0) return false;
        MC2VR_LOG("secondary: upkeep: the selection %08X (class %d, reserve %d, targets %d) isn't available: cycling | frame "
                  "%llu",
                  s, weapon_class(s), reserve(s), targets(human_, s), (unsigned long long)f.number);
        uint32_t from = 0, to = 0;
        cycle(human_, "the selection isn't available", &from, &to);
        read(human_);
        const Item *now = st_.item(st_.sel.selected);
        if (now != nullptr && !now->available && now->dock != 0) place(human_, now->weapon, "nothing is available");
        upkeep_ = Key{st_.sel.selected, now != nullptr && now->available, available_set()};
        return true;
    }

    // Which secondaries are available (a signature: any change re-runs the
    // upkeep).
    uint32_t available_set() const
    {
        uint32_t sig = 0;
        for (int i = 0; i < st_.n; i++) {
            if (st_.items[i].available) sig += st_.items[i].weapon * 2654435761u + 1;
        }
        return sig;
    }

    // Lets go of what the hand holds (hand_use::release): a live projectile
    // dropped, an item re-placed by the dock rule (in the slot while
    // available).
    void let_go(const interaction::Frame &f, int h, const char *why)
    {
        if (st_.hold[h].item == 0 || human_ == 0) return;
        hand_use::release(f, h, human_, held_of(h), why, thrower_);
        st_.hold[h] = HandHold{};
    }

    // One line on every change of the slot's state: the selection, its
    // availability and dock, what the hands hold, the owned secondaries.
    void note_state(const interaction::Frame &f)
    {
        const Item *it = st_.item(st_.sel.selected);
        const Snapshot s{st_.sel.selected, st_.sel.previous, st_.sel.previous_temp, it != nullptr && it->available,
                         it != nullptr ? it->dock : 0, it != nullptr && hidden(it->weapon), st_.hold[0], st_.hold[1],
                         available_set(), st_.n};
        if (s == snap_) return;
        snap_ = s;
        char list[192] = "";
        size_t len = 0;
        for (int i = 0; i < st_.n && len + 24 < sizeof list; i++) {
            const Item &x = st_.items[i];
            const int k = snprintf(list + len, sizeof list - len, "%s%08X%s%s", len ? "," : "", x.weapon,
                                   x.available ? "" : " (unavailable)", x.dock != 0 ? " (docked)" : "");
            if (k > 0) len += (size_t)k;
        }
        MC2VR_LOG("secondary: selection %08X (name %08X, class %d, reserve %d, targets %d) %s, %s%08X%s | hands L %08X%s R "
                  "%08X%s | inv +4/+0x10/+0x14 %08X/%08X/%08X | owned [%s] | frame %llu",
                  s.selected, display_name(s.selected), weapon_class(s.selected), reserve(s.selected),
                  targets(human_, s.selected), s.available ? "available" : "NOT available",
                  s.dock != 0 ? "docked on " : "not docked ", s.dock, s.dock != 0 ? (s.hidden ? " (hidden)" : " (shown)") : "",
                  s.hold[0].item, s.hold[0].live ? " (live)" : "", s.hold[1].item, s.hold[1].live ? " (live)" : "",
                  s.selected, s.previous, s.previous_temp, list, (unsigned long long)f.number);
    }

    static const char *prompt_text(uint16_t kind, uint32_t id, char *out, size_t n)
    {
        const uint32_t name = display_name(id);
        char item[24] = "";
        if (name != 0) snprintf(item, sizeof item, " [0x%08X]", name);
        switch (kind) {
        case kDocked: snprintf(out, n, "Grab%s", item); return out;
        case kLabel:
            if (name == 0) return nullptr;
            snprintf(out, n, "[0x%08X]", name);
            return out;
        default: return nullptr;
        }
    }

    struct Key {
        uint32_t selected = 0xffffffffu;
        bool available = false;
        uint32_t available_set = 0;
        bool operator==(const Key &o) const
        {
            return selected == o.selected && available == o.available && available_set == o.available_set;
        }
    };
    struct Snapshot {
        uint32_t selected = 0xffffffffu, previous = 0, previous_temp = 0;
        bool available = false;
        uint32_t dock = 0;
        bool hidden = false;
        HandHold hold[kHands];
        uint32_t available_set = 0;
        int n = -1;
        bool operator==(const Snapshot &o) const
        {
            return selected == o.selected && previous == o.previous && previous_temp == o.previous_temp &&
                   available == o.available && dock == o.dock && hidden == o.hidden && hold[0] == o.hold[0] &&
                   hold[1] == o.hold[1] && available_set == o.available_set && n == o.n;
        }
    };

    uint32_t human_ = 0;
    State st_;
    Key upkeep_;
    Snapshot snap_;
    body_slot::Thrower thrower_{"secondary"};
};

Provider g_provider;

} // namespace

interaction::Provider &interaction_provider() { return g_provider; }

} // namespace mc2vr::secondary_slot
