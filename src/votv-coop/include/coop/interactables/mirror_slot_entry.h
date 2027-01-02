// coop/interactables/mirror_slot_entry.h -- a device never takes a prop that is another machine's to take.
//
// A device takes a prop by its own overlap: a drive entering a receiver port, a drive box or the rack, a module
// entering a desk or radar slot, a lid or a reel entering a reel case or the tape wall. Where another player carries that prop,
// it is a mirror its carrier's pose stream moves, and the device would take it natively, outside every lane: it seats
// a prop its carrier still holds, and a port's insert drops THIS peer's own grab. So the script gate refuses the entry
// for a prop a remote player carries, and for a device one carries; the carrier's take reaches the others through the
// device's own lane or the relayed destroy. A client also refuses it for a prop the host streams (a float, a coast):
// the host's world takes that one. The floppy slot's entry is the same rule for a disc in transit
// (coop/interactables/floppy_slot_entry). The drone takes its sack by a call of its own, refused on every connected
// client, whoever carries the sack: the host's drone takes it for every peer, and its state and the sack's destroy bring
// that here. What this player carries, or threw and still flies itself, is not refused by an entry; a throw or drop of its
// own that the host flies is the host's stream like any other. One take is not refused yet, since no lane carries what it
// changes and a refusal would only hide that: the back panel the desk's frame destroys into its panel state. Game thread.

#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::mirror_slot_entry {

// Register the watches on every device's overlap entry and the drone's take of its sack. Idempotent. Session install.
void Install(coop::net::Session* session);

// [dev] the drills' read: the entries this peer refused.
uint64_t Refused();

// The session's counts. Session end.
void OnDisconnect();

}  // namespace coop::mirror_slot_entry
