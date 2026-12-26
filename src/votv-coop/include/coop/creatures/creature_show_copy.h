// coop/creatures/creature_show_copy.h -- the client's half of the creature shows: a CreatureShow played on the mirror
// of the host's creature. An act (a sound, an effect, a burst, a sound that does not loop) is played when it arrives
// and lost when no copy is bound; a state (a montage, a looping sound, a stop, a look) waits for the copy's bind, the
// newest per place, and a held montage goes on from where the host's has come to. Only a marked mirror of a family
// with a graph is touched. Coop layer; game thread.

#pragma once

#include "coop/net/protocol.h"

#include <cstdint>

namespace coop::npc_mirror_brain {
struct Look;
}  // namespace coop::npc_mirror_brain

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

// [dev] The drill's observer of a copy's looks: at its bind, before what was held for it is applied, and before and
// after each look is written. `look` and `value` are the written one's, null and 0 at a bind. Game thread.
enum class LookPoint : uint8_t { Bind, Writing, Written };
using LookObserver = void (*)(LookPoint point, uint32_t eid, void* mirror, const coop::npc_mirror_brain::Look* look,
                              int32_t value);
void SetLookObserver(LookObserver observer);
// [dev] The shows for `eid` refused so far while the drill is on, and whether anything waits for its copy.
uint32_t Missed(uint32_t eid);
bool Holds(uint32_t eid);

// [dev] The drill's seams. InApply: a show is being played on a copy now, so the drill's hooks tell the copy's own
// calls from the host's. Received: how many CreatureShows for `eid` have come to this guest while the drill is on.
bool InApply();
uint32_t Received(uint32_t eid);
// [dev] The sounds with no place (PlaySound2D) played on this guest since the process began; `lastSound` the newest's
// asset, null when none played.
uint32_t FlatPlayed(void*& lastSound);

}  // namespace coop::creature_show_copy
