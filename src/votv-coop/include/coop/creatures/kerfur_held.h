// coop/creatures/kerfur_held.h -- what a guest's copy of a kerfur Omega holds: its mirror of the host's prop, shown in
// the hand as the game's own take leaves it. The host's look carries the prop's element id
// (coop/creatures/npc_mirror_families). Game thread.
//
// MTA keeps an attachment on the attached element (CStaticFunctionDefinitions.cpp:1602-1651,
// CEntityAddPacket.cpp:122-134); here it is a fact of the kerfur, because the game's field is the kerfur's `holdObject`
// and a creature's looks already reach a joiner.

#pragma once

#include <cstdint>

namespace coop::kerfur_held {

// The host's word: `copy` (element `kerfurEid`) holds the prop `propEid`, 0 nothing. Shown when the prop's mirror is
// here, else at its bind; two frames later in either case, once the hands are posed.
void Want(void* copy, uint32_t kerfurEid, uint32_t propEid);

// Whether `copy` holds something, or was told of a prop it does not show yet.
bool HoldsOrAwaits(void* copy);

// A prop mirror bound at `eid`: a copy that waits for it shows it now. The pending give is told too
// (coop/creatures/kerfur_command_take).
void OnPropBound(uint32_t eid, void* actor);

// `copy` ends: what it holds is let go.
void End(void* copy);

// The world changes or the session ends: every copy is forgotten, nothing is touched.
void Forget();

// Per frame: a prop on its way into a hand is put there, and the hands of the copies that hold something are moved.
void Tick();

namespace dev {   // the held drill reads this
// The element id of the newest prop put into a copy's hand; 0 before the first.
uint32_t LastPutEid();
}  // namespace dev

}  // namespace coop::kerfur_held
