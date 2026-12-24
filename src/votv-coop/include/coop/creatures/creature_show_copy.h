// coop/creatures/creature_show_copy.h -- the client's half of the creature shows: a CreatureShow played on the mirror
// of the host's creature. An act (a sound, an effect, a burst, a sound that does not loop) is played when it arrives
// and lost when no copy is bound; a state (a montage, a looping sound, a stop, a look) waits for the copy's bind, the
// newest per place, and a held montage goes on from where the host's has come to. Only a marked mirror of a family
// with a graph is touched. Coop layer; game thread.

#pragma once

#include "coop/net/protocol.h"

#include <cstdint>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::creature_show_copy {

// Take the session and register the world-change drop of the held states. Idempotent.
void Install(coop::net::Session* session);

// A CreatureShow that passed creature_show_wire::Take, on a client.
void OnShow(const coop::net::CreatureShowPayload& p);

// The mirror of `eid` was bound (spawned or adopted): its class's lists are built, the states held for it are played.
void OnMirrorBound(uint32_t eid);

// The creature of `eid` ended: what was held for it, and the host's words about its copy, go.
void OnMirrorEnded(uint32_t eid);

// Session end: the held states and the host's words go, and what was refused is said.
void OnDisconnect();

// A boot check of what a held timeline look is aged to and of what counts as news of a look.
bool RunSelftest();

// [dev] The drill's seams. InApply: a show is being played on a copy now, so the drill's hooks tell the copy's own
// calls from the host's. Received: how many CreatureShows for `eid` have come to this guest while the drill is on.
bool InApply();
uint32_t Received(uint32_t eid);

}  // namespace coop::creature_show_copy
