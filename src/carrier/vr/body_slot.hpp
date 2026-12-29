// What the VR body slots share (docs/body_slots.md): a slot is a hardpoint
// on the player rig (assets/rigs/player_gear.toml) showing one item, grabbed
// from there by a tracked hand, used from the hand, returned on release. The
// secondary slot (vr/secondary_slot: the selected explosive, an engine-docked
// object) and the support slot (vr/support_slot: the selected support's
// designator, a display prop until it's out) are the providers; this is the
// plumbing they both use, nothing slot-specific (what a hand does with what
// it holds is vr/hand_use):
//   - the item's physical link to the human (into a palm, back to the slot);
//   - the slot's interactable (a grab point within reach of a palm) and its
//     claim on the use button (the slot's cycle);
//   - the hand's aim (out of the palm) and the by-hand throw: the game's
//     pull (Weapon_PullTriggerByHand + Human_CreateExplosiveProp into the
//     palm), the game's throw speed along the hand's aim
//     (Player_ComputeThrowVelocity, Weapon_ReleaseTriggerByHand), the drop
//     (speed < 0), and the aim indicator (interaction::Aim).
// Update thread.
#pragma once

#include <cstdint>

#include "game/weapons.hpp"
#include "vr/interaction.hpp"
#include "vr/vec_math.hpp"

namespace mc2vr::body_slot {

inline constexpr uint32_t kPalm[interaction::kHands] = {game::human_hardpoint::kLeftPalm,
                                                         game::human_hardpoint::kRightPalm};
// The hand whose palm is this hardpoint, -1 = neither.
int palm_hand(uint32_t parent);

// ---- the engine: links and poses ----
bool hidden(uint32_t handle);  // no scene instance, or its hidden bit
bool pose_of(uint32_t handle, math::Vec3 *pos);
// The physical link of handle to the human's hardpoint `parent` (identity local).
void link_to(uint32_t human, uint32_t handle, uint32_t parent);
// The parent hardpoint of a handle's physical link to the human (0 = none).
uint32_t link_parent(uint32_t human, uint32_t handle);

// ---- the by-hand throw ----
// The pull from a tracked hand: Weapon_CanFire, Weapon_PullTriggerByHand,
// Human_CreateExplosiveProp into `palm`. Returns the projectile (0: refused;
// why). `available` names the refusal when the weapon can't fire.
uint32_t begin_throw(uint32_t human, uint32_t weapon, uint32_t palm, bool available, const char **why);
// The release: Weapon_SetAimDir(dir), Weapon_ReleaseTriggerByHand(weapon,
// speed) (the release at once). speed < 0: a drop.
bool release_throw(uint32_t weapon, const math::Vec3 &dir, float speed);
// The game's throw (Player_ComputeThrowVelocity, reimplemented) from an aim
// direction (the VR hand's): the release direction and speed. player0_plus0
// gets the player's +0 (the speed's 1/7 rule; logs).
bool throw_velocity(uint32_t weapon, const math::Vec3 &aim, math::Vec3 *dir, float *speed, int *player0_plus0);
// The stock aim ray (player +0x13c), a fallback aim.
bool player_aim(math::Vec3 *dir);

// The release direction the hand gives (the aim): out of the palm, as at the
// start of a throw (the palm faces the target), turned into the world; the
// last good one while the grip isn't located; the stock aim ray before any.
// The grip poses are OpenXR's as located (vr/tracking keeps them raw; STAGE
// -> world is a rotation, so the axes keep their handedness; live
// 2026-12-26: grip -Z pointed where the thumb sticks out, as the spec says):
// +X is the palm normal, away from the palm in the left hand and into it in
// the right, so out of the palm is +X (left), -X (right).
extern const char *const kAimAxis[interaction::kHands];
class Aims {
public:
    math::Vec3 of(const interaction::Frame &f, int h);

private:
    math::Vec3 last_[interaction::kHands];
    bool ok_[interaction::kHands] = {};
};

// A hand's throw of a thrown weapon: the pull, the aim indicator, the throw
// and the drop, each logged with the slot's prefix ("secondary", "support").
class Thrower {
public:
    explicit Thrower(const char *prefix) : prefix_(prefix) {}
    // The pull into hand h's palm; the projectile (0: refused, logged).
    uint32_t pull(const interaction::Frame &f, int h, uint32_t human, uint32_t weapon, bool available, int reserve);
    // The aim indicator: the release from `from` (the item or its
    // projectile) along the game's throw for the hand's aim.
    void aim(const interaction::Frame &f, interaction::Publisher &out, int h, uint32_t weapon, uint32_t from);
    // The trigger's release with the projectile in hand: the game's throw,
    // aimed by the hand.
    void throw_it(const interaction::Frame &f, int h, uint32_t human, uint32_t weapon, uint32_t projectile);
    // A live projectile let go of (the engine's speed < 0 release).
    void drop(const interaction::Frame &f, int h, uint32_t weapon, uint32_t projectile, const char *why);

private:
    bool throw_now(const interaction::Frame &f, int h, uint32_t weapon, uint32_t from, math::Vec3 *origin,
                   math::Vec3 *dir, float *speed, math::Vec3 *hand_dir, int *plus0);

    const char *prefix_;
    Aims aims_;
    uint64_t pulled_[interaction::kHands] = {};  // the frame of each hand's last pull (cook time, logs)
};

// ---- the interaction side ----
// The slot's item as an interactable: a grab point at pos for a palm within
// reach (ringed, prompted).
interaction::Interactable slot_item(const interaction::Frame &f, uint16_t kind, uint32_t id, int priority,
                                    const math::Vec3 &pos, float reach);
// A claim on hand h's use button (the slot's cycle), for a hand holding the slot's item.
void claim_use(interaction::Publisher &out, int h, uint16_t kind, uint32_t id, int priority);

} // namespace mc2vr::body_slot
