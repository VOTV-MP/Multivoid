// ue_wrap/engine/body_contacts.h -- a body's contact pairs made anew, for the moment its simulation is switched on.
//
// The physics engine writes into a contact pair, as it makes the pair, that one of its two bodies does not simulate, and a
// switch of that body does not rewrite it while the pair is live. A body switched on while it touches one that is awake
// therefore stays unmovable to the solver in that pair: it falls through what should hold it, and what it falls on is pushed as
// by a weight that cannot give way. Taken out of the simulation and put back, its shapes meet their neighbours again, and the
// pairs are made for two bodies that both move.

#pragma once

#include <cstdint>

namespace ue_wrap::engine {

// Takes `component`'s shapes out of the simulation and puts them back, in one call, and leaves every setting as it was. The body
// itself stays, with its joints; queries stay on, so no overlap begins or ends by it. Meant for a body that does not simulate:
// what it is given afterwards (a speed, sleep) is kept.
//
// Done for a mesh whose collision takes part in physics. Left as it is: a skeletal mesh, whose bodies have settings of their
// own; a component without collision, which has no pairs. A body of another component welded to this one keeps its pairs. True
// when the shapes went out and in. Game thread.
bool RenewContactPairs(void* component);

// How many renewals ran in this process, and the [dev] red: from here on none does.
uint64_t ContactRenewals();
void SetContactRenewalsOff(bool off);

}  // namespace ue_wrap::engine
