// coop/interactables/atv_wash.h -- a player's wash of an ATV's body (AtvWash), whichever machine syncs that ATV.
//
// An ATV's dirt is its syncer's: every other copy takes it from the syncer's block (atv_condition_sync), so a sponge's
// stroke or a pressure washer's drop on a mirror fell on that copy alone and the next block put the dirt back. The game
// lowers it in one body, ATV_C::cleanSponge. A machine that does not sync the ATV sends what that body took off: a client
// asks the host, which judges the sender (its world, the tool in its hand, its reach) and lowers its own copy, or hands the
// fall to the client that syncs the ATV; the host's own wash of an ATV a client syncs goes to that client the same way.
// The syncer's block then carries the result to all. A client whose wash the host judges and refuses is told the dirt the
// host's copy holds and writes it back; a malformed or over-budget ask gets no answer, and a client that took the ATV over
// while the answer was on its way keeps its own lowered dirt. Falls add up until they pass the block's own dirt step, so a
// spray's many small drops are a few messages, and no timer runs. docs/vehicles.md carries the lane.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct AtvWashPayload;
}  // namespace coop::net

namespace coop::atv_wash {

// Idempotent: caches `session` and registers the watch on ATV_C::cleanSponge, once.
void Install(coop::net::Session* session);

// HOST: a client's wash. CLIENT: the host's hand-over of a wash to this ATV's syncer, or the dirt of a refused one. Game thread.
void OnWash(coop::net::Session& session, const coop::net::AtvWashPayload& payload, uint8_t senderSlot);

// Session end: the counters are said and cleared, the falls not yet sent dropped, the senders' budgets filled.
void OnDisconnect();

}  // namespace coop::atv_wash
