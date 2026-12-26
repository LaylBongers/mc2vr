// VR controls (docs/input_injection.md): the controllers' game commands
// (tracking::Command: move, turn, use) and the one remaining pad binding.
//
// The commands are post-remap input (the runtime binds them), so they enter
// where the engine's input already has their meaning, not through the pad's
// bytes:
//   - move answers the on-foot controller's move-stick reads
//     (ControllerPlayer_UpdateOnFoot's Input_GetAxis(9, 0xa) / (0xb, 0xc),
//     hooks/controls.cpp), gated by the same binding mask;
//   - use answers the player's use-button queries (Input_WasPressed /
//     Input_WasReleased of id 5 at the sites that mean "use": the on-foot
//     context action, carrying, a seat's exit, the script button events),
//     except a press the interaction system's claim took (a hand at the
//     belt: the secondary cycle);
//   - sprint answers the on-foot controller's L3 queries (Input_WasPressed
//     and Input_IsDown of id 0x13: the sprint, which a click latches until
//     stopping or raising the weapon); a click while sprinting ends the
//     sprint instead (the sprint-off character command,
//     reimpl/physics/human_commands.hpp);
//   - turn is snap turn, taken by the first-person view
//     (reimpl/camera/cam_human_update.cpp), gated by the look ids' mask.
// The pad binding: the right fire action -> RT while the interaction system
// has the right hand suspended by a stock item (the airstrike designator, a
// temporary weapon), merged into the player's pad bytes.
#pragma once

#include "game/input.hpp"
#include "vr/tracking.hpp"

namespace mc2vr::controls {

// PadState_UpdateMasks (reimpl/input/pad_masks.cpp), update thread, once per
// frame per pad before the masks: for the primary player's pad, samples this
// frame's commands (the move stick past its dead zone, the use edges, the
// snap edge) and merges the RT binding.
void on_pad_bytes(game::PadState *pad);

// The binding is the VR player's (player 0's, player +0x38).
bool is_vr_player(const game::InputBinding *binding);

// This frame's move command as the axis the pair asks for (the move stick's
// (9, 0xa): left − right; (0xb, 0xc): up − down; -1..1), 0 for other pairs.
float move_axis(int id_pos, int id_neg);

// Something other than the sprint button ends the VR player's sprint (the
// physical crouch, vr/crouch.hpp), update thread: as the sprint button's own
// toggle does, the sprint-off character command when the engine's sprint is
// on, and the sprint button withheld from the L3 queries until released (its
// held query would re-post the sprint): the sprint stays off until the next
// click. True when it ended one.
bool end_sprint();

// This frame's state of the button command standing in for a logical pad id
// (id 5: use; id 0x13: sprint); false for other ids.
// Use (id 5) is withheld while the interaction system's claim took its press
// (interaction::button_taken, docs/interaction_input.md "Claimable buttons").
bool button_pressed(int pad_id);
bool button_released(int pad_id);
bool button_down(int pad_id);

// This frame's sampled state of a button command (kUse, kSprint), whoever it
// goes to: the interaction system's claimable buttons (Frame::button).
bool command_down(tracking::Command c);

// The camera (CamHuman's first-person view), once per frame after the player
// update: this frame's snap turn as a yaw delta in radians, 0 for none or
// while the base mode's controls don't see the look stick. Taken once.
float take_snap_turn();

// conf: snap_turn_deg=<degrees> (10..90, default 45).
bool set_snap_turn(const char *value);

// 10 s window report.
void report_window();

} // namespace mc2vr::controls
