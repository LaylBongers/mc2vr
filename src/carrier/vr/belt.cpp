// VR belt items — see belt.hpp and docs/belt.md. The engine reads and calls
// are belt_engine.cpp's.

#include "vr/belt.hpp"

#include <cstdio>

#include "game/weapons.hpp"
#include "log.hpp"
#include "vr/belt_engine.hpp"
#include "vr/interaction.hpp"
#include "vr/interaction_game.hpp"
#include "vr/vec_math.hpp"

namespace mc2vr::belt {

namespace {

using namespace engine;
using game::WeaponClass;
using interaction::kHands;
using math::Vec3;

constexpr float kReach = 0.20f;     // m, palm to the item's origin
constexpr int kPriority = 15;       // between a slot draw (20) and a ground gun (10)
constexpr int kClaimPriority = 10;  // the use button's claim (the only claimer so far)
constexpr uint32_t kPalm[kHands] = {game::human_hardpoint::kLeftPalm, game::human_hardpoint::kRightPalm};

enum Kind : uint16_t {
    kDocked = 1,  // interactable: the docked secondary; prompt: grab it
    kHeld,        // hold: a belt item in the hand (or its projectile)
    kPromptUse,   // prompt (the held item's): the trigger uses it (the class's verb)
    kPromptLive,  // prompt: the projectile is in hand, releasing the trigger throws
    kCycle,       // claim (use): the next secondary
};

// What the hand's trigger does to a secondary of this class (prompts); null =
// nothing (a proximity mine or a designator would get theirs here).
const char *use_verb(uint32_t weapon)
{
    if (of_class(weapon, WeaponClass::kThrown)) return "throw";
    if (of_class(weapon, WeaponClass::kTrigger)) return "detonate";
    return nullptr;
}

// What a hand holds of the belt's, read from the engine (derive_holds).
struct HandHold {
    uint32_t item = 0;  // the secondary (the hold's id); 0 = none
    bool live = false;  // its projectile is in the hand (inv +0x1c on this palm): cooking
    bool operator==(const HandHold &o) const { return item == o.item && live == o.live; }
};

const char *hand_name(int h) { return interaction::hand_name(h); }

// The release direction the hand gives (the aim): out of the palm, as at the
// start of a throw (the palm faces the target), turned into the world; the
// last good one while the grip isn't located; the stock aim ray before any.
// The grip poses are OpenXR's as located (vr/tracking keeps them raw; STAGE
// -> world is a rotation, so the axes keep their handedness; live
// 2026-12-26: grip -Z pointed where the thumb sticks out, as the spec says):
// +X is the palm normal, away from the palm in the left hand and into it in
// the right, so out of the palm is +X (left), -X (right).
constexpr float kPalmOutX[kHands] = {1.0f, -1.0f};
const char *const kAimAxis[kHands] = {"grip +X (out of the left palm)", "grip -X (out of the right palm)"};
class Aims {
public:
    Vec3 of(const interaction::Frame &f, int h)
    {
        if (f.grip_ok(h)) {
            const Vec3 stage = math::rotate(f.hand[h].grip.rot, Vec3{kPalmOutX[h], 0.0f, 0.0f});
            Vec3 world;
            if (math::normalize(math::rotate(f.stage_to_world, stage), &world)) {
                last_[h] = world;
                ok_[h] = true;
            }
        }
        if (ok_[h]) return last_[h];
        Vec3 d{0.0f, 0.0f, 1.0f};
        player_aim(&d);
        return d;
    }

private:
    Vec3 last_[kHands];
    bool ok_[kHands] = {};
};

// The engine state the belt reads each pass.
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
    Provider() : interaction::Provider("belt") {}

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
            const uint16_t prompt = hh.live ? kPromptLive : use_verb(hh.item) != nullptr ? kPromptUse : 0;
            out.hold(h, kHeld, hh.item, prompt, hh.item);
            // The use button cycles the secondaries while a hand holds one.
            claim(out, h, hh.item);
            // The aim indicator: where the throw would go now.
            if (of_class(hh.item, WeaponClass::kThrown)) aim(f, out, h);
        }

        // The docked secondary (the dock rule docks only the selected,
        // available one), on its dock, at its world pose.
        const Item *it = st_.item(st_.sel.selected);
        if (it == nullptr || it->dock == 0 || it->parent != it->dock || hidden(it->weapon)) return;
        Vec3 pos;
        if (!pose_of(it->weapon, &pos)) return;
        interaction::Interactable x;
        x.kind = kDocked;
        x.id = it->weapon;
        x.priority = kPriority;
        x.has_point = true;
        x.point = pos;
        x.indicator = true;
        x.prompt = true;
        x.reach = kReach;
        for (int h = 0; h < kHands; h++) {
            if (!f.hand[h].palm_ok) continue;
            x.hand[h].dist = math::distance(x.point, f.hand[h].palm);
            x.hand[h].ok = x.hand[h].dist < kReach;
            x.hand[h].has_point = true;
            x.hand[h].point = x.point;
            // A hand at the belt item claims the use button (the cycle).
            if (x.hand[h].ok && st_.hold[h].item == 0) claim(out, h, it->weapon);
        }
        out.add(x);
    }

    void activate(const interaction::Frame &f, int hand, const interaction::Interactable &it) override
    {
        if (it.kind != kDocked || st_.item(it.id) == nullptr) return;
        link_to(f.character, it.id, kPalm[hand]);
        MC2VR_LOG("belt: %s hand took %08X (name %08X, class %d, reserve %d) from its dock (palm %08X, %.3f m away) | "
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
        if (in.fire.pressed && !hh.live && of_class(hh.item, WeaponClass::kThrown)) return pull(f, hand);
        if (in.fire.pressed && of_class(hh.item, WeaponClass::kTrigger)) {
            fire_detonator(f, hand);
            return false;
        }
        if (in.fire.released && hh.live) return throw_it(f, hand);
        return false;
    }

    bool press(const interaction::Frame &f, const interaction::Claim &c) override
    {
        if (c.kind != kCycle || human_ == 0) return false;
        for (int h = 0; h < kHands; h++) {
            if (!st_.hold[h].live) continue;
            MC2VR_LOG("belt: cycle refused: the %s hand holds %08X's live projectile %08X | frame %llu", hand_name(h),
                      st_.hold[h].item, st_.sel.projectile, (unsigned long long)f.number);
            return false;
        }
        uint32_t from = 0, to = 0;
        if (!cycle(human_, "use", &from, &to) || to == from) return false;
        // A hand holding the old selection takes the new one (the switch
        // re-placed both: the old one off the belt, the new one on it).
        bool changed = false;
        for (int h = 0; h < kHands; h++) {
            if (st_.hold[h].item != from) continue;
            changed = true;
            if (to == 0 || !available(human_, to)) continue;
            link_to(human_, to, kPalm[h]);
            MC2VR_LOG("belt: %s hand now holds %08X (the new selection) | frame %llu", hand_name(h), to,
                      (unsigned long long)f.number);
        }
        return changed;
    }

    const char *describe(interaction::Text what, uint16_t kind, uint32_t id, char *buf, size_t n) const override
    {
        switch (what) {
        case interaction::Text::kKind:
            return kind == kDocked ? "belt item" : kind == kHeld ? "held belt item" : kind == kCycle ? "cycle" : "?";
        case interaction::Text::kPrompt: return prompt_text(kind, id, buf, n);
        case interaction::Text::kHand: return nullptr;
        }
        return nullptr;
    }

private:
    // The engine state: the owned secondaries, the selection, and what each
    // hand holds (a secondary linked to its palm; the held projectile, inv
    // +0x1c, linked to its palm: cooking, its weapon the busy one).
    void read(uint32_t human)
    {
        st_.n = secondaries(human, st_.items, kMaxOwned);
        st_.sel = selection(human);
        for (int h = 0; h < kHands; h++) {
            HandHold hh;
            if (st_.sel.projectile != 0 && link_parent(human, st_.sel.projectile) == kPalm[h]) {
                hh.item = st_.sel.busy != 0 ? st_.sel.busy : st_.sel.selected;
                hh.live = true;
            } else {
                for (int i = 0; i < st_.n && hh.item == 0; i++) {
                    if (st_.items[i].parent == kPalm[h]) hh.item = st_.items[i].weapon;
                }
            }
            st_.hold[h] = hh;
        }
    }

    // The selection upkeep: the belt offers the selection only while it's
    // available. Acts on a change of (selection, its availability, the set
    // of available secondaries), once nothing stands in the way:
    //   - a hand holds the selection: the hand decides (the let-go re-places);
    //   - unavailable while a weapon is busy, a projectile is in hand or the
    //     inventory is locked: wait (the throw, a reload, a script; retried
    //     each frame, then the stock switch isn't refused);
    //   - available: placed (docked if it isn't);
    //   - unavailable: the belt's cycle (the stock switch, which also
    //     destroys a fired detonator); landing on nothing available, the
    //     selection is placed off the belt, and the latch holds until an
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
        MC2VR_LOG("belt: upkeep: the selection %08X (class %d, reserve %d, targets %d) isn't available: cycling | frame "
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

    void claim(interaction::Publisher &out, int h, uint32_t item)
    {
        interaction::Claim c;
        c.button = interaction::Button::kUse;
        c.hand = h;
        c.priority = kClaimPriority;
        c.kind = kCycle;
        c.id = item;
        c.prompt_kind = kCycle;
        c.prompt_target = item;
        out.claim(c);
    }

    // The hand's throw now: from the item (or its projectile) along the
    // game's throw for the hand's aim.
    bool throw_now(const interaction::Frame &f, int h, Vec3 *origin, Vec3 *dir, float *speed, Vec3 *hand_dir,
                   int *plus0)
    {
        const HandHold &hh = st_.hold[h];
        if (!pose_of(hh.live ? st_.sel.projectile : hh.item, origin)) {
            if (!f.hand[h].palm_ok) return false;
            *origin = f.hand[h].palm;
        }
        *hand_dir = aims_.of(f, h);
        return throw_velocity(hh.item, *hand_dir, dir, speed, plus0);
    }

    void aim(const interaction::Frame &f, interaction::Publisher &out, int h)
    {
        Vec3 origin, dir, hand_dir;
        float speed = 0.0f;
        if (!throw_now(f, h, &origin, &dir, &speed, &hand_dir, nullptr)) return;
        interaction::Aim a;
        a.on = true;
        a.origin = origin;
        a.velocity = dir * speed;
        out.aim(h, a);
    }

    // The trigger on a thrown item: the projectile into this hand (cooking
    // from now), the item re-placed (on the belt while it has ammo).
    bool pull(const interaction::Frame &f, int h)
    {
        const uint32_t item = st_.hold[h].item;
        const char *why = nullptr;
        const uint32_t projectile = begin_throw(human_, item, kPalm[h], &why);
        if (projectile == 0) {
            MC2VR_LOG("belt: %s hand's trigger on %08X: no throw (%s; reserve %d) | frame %llu", hand_name(h), item,
                      why != nullptr ? why : "?", reserve(item), (unsigned long long)f.number);
            return false;
        }
        pulled_[h] = f.number;
        MC2VR_LOG("belt: %s hand pulled %08X: projectile %08X in the %s palm (link parent %08X), reserve now %d, fuse "
                  "running | frame %llu",
                  hand_name(h), item, projectile, hand_name(h), link_parent(human_, projectile), reserve(item),
                  (unsigned long long)f.number);
        place(human_, item, "its projectile is in the hand");
        return true;
    }

    // The trigger's release with the projectile in hand: the game's throw,
    // aimed by the hand.
    bool throw_it(const interaction::Frame &f, int h)
    {
        const uint32_t weapon = st_.hold[h].item, projectile = st_.sel.projectile;
        Vec3 origin, dir, hand_dir;
        float speed = 0.0f;
        int plus0 = 0;
        if (!throw_now(f, h, &origin, &dir, &speed, &hand_dir, &plus0)) {
            dir = {0.0f, -1.0f, 0.0f};
            speed = -1.0f;  // no throw computed: a drop
        }
        const bool ok = release_throw(weapon, dir, speed);
        const Selection sel = selection(human_);
        MC2VR_LOG("belt: %s hand threw %08X's projectile %08X%s after %llu frames: hand dir (%.2f %.2f %.2f) -> dir (%.2f "
                  "%.2f %.2f) at %.1f m/s (aim %s, player +0 = %d) from (%.2f %.2f %.2f) | after: inv +0x1c %08X, rw +0x20 %08X, "
                  "selected %08X, reserve %d | frame %llu",
                  hand_name(h), weapon, projectile, ok ? "" : " (Weapon_ReleaseTriggerByHand REFUSED)",
                  (unsigned long long)(f.number - pulled_[h]), hand_dir.x, hand_dir.y, hand_dir.z, dir.x, dir.y, dir.z,
                  speed, kAimAxis[h], plus0, origin.x, origin.y, origin.z, sel.projectile, last_projectile(weapon),
                  sel.selected, reserve(weapon), (unsigned long long)f.number);
        return true;
    }

    void fire_detonator(const interaction::Frame &f, int h)
    {
        const uint32_t weapon = st_.hold[h].item;
        const int before = targets(human_, weapon);
        const char *why = nullptr;
        const bool ok = detonate(human_, weapon, &why);
        MC2VR_LOG("belt: %s hand fired detonator %08X at %d target(s): %s; link flags now %02X | trigger event queued "
                  "(TriggerEventQueue_Post); the next WeaponSystem_FrameUpdate fires them | frame %llu",
                  hand_name(h), weapon, before, ok ? "Player_DetonateTrigger ran" : (why != nullptr ? why : "?"),
                  link_flags(human_, weapon), (unsigned long long)f.number);
    }

    // Lets go of what the hand holds: a live projectile dropped, an item
    // re-placed by the dock rule (on the belt while available).
    void let_go(const interaction::Frame &f, int h, const char *why)
    {
        const HandHold hh = st_.hold[h];
        if (hh.item == 0 || human_ == 0) return;
        if (hh.live) {
            const bool ok = release_throw(hh.item, Vec3{0.0f, -1.0f, 0.0f}, -1.0f);
            MC2VR_LOG("belt: %s hand dropped %08X's live projectile %08X (%s)%s | frame %llu", hand_name(h), hh.item,
                      st_.sel.projectile, why, ok ? "" : " (Weapon_ReleaseTriggerByHand REFUSED)",
                      (unsigned long long)f.number);
        } else {
            place(human_, hh.item, why);
        }
        st_.hold[h] = HandHold{};
    }

    // One line on every change of the belt's state: the selection, its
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
        MC2VR_LOG("belt: selection %08X (name %08X, class %d, reserve %d, targets %d) %s, %s%08X%s | hands L %08X%s R "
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
        case kPromptUse: snprintf(out, n, "Trigger: %s%s", use_verb(id) != nullptr ? use_verb(id) : "use", item); return out;
        case kPromptLive: snprintf(out, n, "Release trigger: throw"); return out;
        case kCycle: snprintf(out, n, "Use: next"); return out;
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
    uint64_t pulled_[kHands] = {};  // the frame of each hand's last pull (cook time, logs)
    Aims aims_;
};

Provider g_provider;

} // namespace

interaction::Provider &interaction_provider() { return g_provider; }

} // namespace mc2vr::belt
