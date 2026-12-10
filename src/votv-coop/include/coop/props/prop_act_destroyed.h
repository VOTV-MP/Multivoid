// coop/props/prop_act_destroyed.h -- the props a slot's committed uses ended on the host, kept a moment (the last four per slot).
//
// A client's use of a prop (an eat) commits on the host, which destroys the prop at once; a family verb the client asks after the use
// (an eaten food's leftover) is queued behind the commit and arrives when the prop is gone. The family judges it against this
// record: the prop's class and the place it stood. Gameplay layer (principle 7). Game thread.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>

namespace coop::prop_act_destroyed {

// HOST: a committed use of `slot` is about to end `actor`, the prop of element `eid`: its class and place are kept.
void Note(uint8_t slot, uint32_t eid, void* actor);

// HOST: the prop of element `eid` that one of `slot`'s commits ended, among the last four: its class name and the place it stood.
bool DestroyedFor(uint8_t slot, uint32_t eid, std::wstring& cls, ue_wrap::FVector& at);

// HOST: the slot left, or the session ended: its record goes.
void Clear(uint8_t slot);

}  // namespace coop::prop_act_destroyed
