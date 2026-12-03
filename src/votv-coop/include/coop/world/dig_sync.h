// coop/world/dig_sync.h -- the ground's buried loot and the holes dug into it are the host's.
//
// The underground spawner buried loot (a dirthole_item_C) around each machine's own player, and a shovel's dig (a
// dirthole_C, whose begin play reveals the buried item within 40 cm) dug and revealed on its own machine. Now:
//   SPAWNER -- a client's timer is refused; after its own run the host runs it once more around each client's body.
//              Buried items cross on the building lane (coop/building: three classes of its family); their copies never expire.
//   DIG     -- a hole's reveal is refused on a client. A hole its own player dug goes to the host (DigAsk: place,
//              rotation, ground) and is taken away here; the host judges it (the sender within 5 m, three a second)
//              and digs the same hole, whose reveal the prop lanes carry to every player.
//   HOLES   -- a hole is no save's: the host names each of its own (DigHole) to every client, and to a client whose
//              world comes ready, and names its going; a client shows a copy. A copy's dirt-ball touch is refused (the
//              host's ball fills the host's hole); a copy its player filled by hand goes to the host, which fills its
//              own when that player is within 10 m.
// Game thread.

#pragma once

namespace coop::net {
class Session;
struct DigAskPayload;
struct DigHolePayload;
}  // namespace coop::net

namespace coop::dig_sync {

void Install(coop::net::Session* session);
void Tick();

void OnAsk(int senderSlot, const coop::net::DigAskPayload& p);  // HOST
void OnHole(int senderSlot, const coop::net::DigHolePayload& p);

void OnDisconnect();

}  // namespace coop::dig_sync
