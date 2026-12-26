// coop/creatures/kerfur_inline_turn_on.h -- the turn-on two kerfur boxes make inside their own actionOptionIndex:
// prop_kerfurOmega_col_C and its child prop_kerfurOmega_col_gamer_C spawn the creature and destroy themselves there
// and call no spawnKerfuro, so that body at the turn-on action is their turn-on verb. The watches on it, the action's
// number and the reading of a call are here for the verb's two consumers, kerfur_convert and kerfur_form_assembler.
// Game thread.

#pragma once

#include "ue_wrap/core/script_gate.h"

#include <cstdint>

namespace coop::kerfur_inline_turn_on {

// enum_interactionActions' Activate: the action every kerfur box turns on at.
inline constexpr uint8_t kAction = 8;

// Watch both boxes' actionOptionIndex at the gate, by class name, loaded or not. False when the gate refused one.
bool Watch(int tag, ue_wrap::script_gate::PreFn pre, ue_wrap::script_gate::PostFn post);

enum class Kind : uint8_t { OtherAction, TurnOn, Unreadable };

struct Reading {
    Kind kind;
    bool ownPress;  // a turn-on whose `player` is this machine's own player
};

// What a watched call is, from its parameters. OtherAction for every call while the red arm kerfur_inline_off is set.
Reading Read(const ue_wrap::script_gate::Call& call);

}  // namespace coop::kerfur_inline_turn_on
