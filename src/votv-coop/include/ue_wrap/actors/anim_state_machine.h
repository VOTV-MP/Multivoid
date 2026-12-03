// ue_wrap/actors/anim_state_machine.h -- which MachineIndex the engine's AnimInstance state-machine
// getters (GetCurrentStateName and its siblings) take for one state machine of an AnimBP.
//
// Those getters index the class's anim-node list from its END (UAnimInstance::GetStateMachineInstance
// reads AnimNodeProperties[Num - 1 - MachineIndex] and casts it to FAnimNode_StateMachine), and that list
// is the class's own FStructProperty members whose struct derives from AnimNode_Base, in field order. The
// number in the AnimBP's own graph (StateMachineIndexInClass) is not it, and an index that lands on another
// node casts garbage. So the index is derived from the class's fields, then checked by the state the machine
// reports, and never guessed. Game thread only.

#pragma once

#include <cstdint>

namespace ue_wrap::anim_state_machine {

// The MachineIndex of the state machine of `anim`'s class whose current state is `stateA` or `stateB`
// (an AnimInstance). The class's machines are derived once and logged (node count, each machine's
// property name and index); the choice is made on the first call that finds one in either state and
// kept. -1 when the class has no state machine node or none is in either state yet: the caller reads
// nothing, and the next call asks again.
int32_t MachineIndexInState(void* anim, const wchar_t* stateA, const wchar_t* stateB);

}  // namespace ue_wrap::anim_state_machine
