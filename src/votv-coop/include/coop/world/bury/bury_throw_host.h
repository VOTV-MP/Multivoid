// coop/world/bury/bury_throw_host.h -- the host's judge of a client's shovel throw. The game throws the dirt a shovel holds from a swing's
// notify (mainPlayer_C::throwShovelItem, which spawns a prop_dirtball_C at the shovel component's transform and sets its velocity); a
// client cancels that call (coop/world/bury/bury_throw_client) and asks the host, so the dirtball is born here, the host's own actor,
// and whatever it does to a hole is the host's overlap. An ask is granted when, in this order (an ask past the sender's budget never
// reaches it: counted, said once, dropped unanswered):
//   the sender's hand: the hold it announced ahead of the ask is applied first (hand_item::ApplyOwedNow), then its history must show
//     prop_shovel_C within the hand lane's pace (hand_carry::kHandLagMs);
//   the sender's shovel holds dirt: the host granted a dig of that slot's shovel since its last throw (bury_dig_host::TakeShovelDirt);
//   the place within 300 cm in total of the sender's puppet.
// The velocity's bound is the receive boundary's (bury_wire::AdmitAsk). A refusal is counted, said (once per sender per ten seconds)
// and answered with BuryAnswer Refused(reason); a grant is not answered: the host's dirtball is the effect, and it reaches the other
// peers by the prop lane's steady census like any host actor of its class. Gameplay layer (principle 7); game thread.

// Mid-join: a ball in flight is a garbageClump born with no identity (trash_collect_sync.cpp:178-186), so a joiner gets it as any clump:
// the capture walk mints its eid (prop_element_tracker.cpp:426-445, :478) and the drain sends its PropSpawn and clump generation
// (prop_snapshot.cpp:446-447), or the incremental PropSpawn (:629-630) after the snapshot. Its flight is not streamed.

#pragma once

#include "coop/world/bury/bury_wire.h"

#include "ue_wrap/core/types.h"

#include <cstdint>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::bury_throw_host {

// Stores the session pointer (the judge and its reply read it).
void Install(coop::net::Session* session);

// One admitted BuryAsk Throw from client slot `slot` (HOST).
void OnAsk(uint8_t slot, const coop::bury_wire::Ask& ask);

// The session's end: says what this session judged, and forgets it.
void OnDisconnect();

// DEV-DRILL ONLY (the bury drill's throw_measure arm, coop/dev/bury_drill_throw), game thread: a hook told of each throw granted, with the
// sender's slot, the request id, the host's ball, the place it was spawned at and the velocity it was given.
using GrantHook = void (*)(uint8_t slot, uint32_t requestId, void* ball, const ue_wrap::FVector& at, const ue_wrap::FVector& vel);
void SetGrantHook(GrantHook hook);

}  // namespace coop::bury_throw_host
