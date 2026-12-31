// coop/props/wire_sync.h -- a wire is the host's. Game thread.
// A wire (wire_C, an actor_save keyed actor, not a prop) is drawn with the wire tool between two props, a building
// piece or another wire's end. The host makes every wire: a client's drawing is taken down where it ends and asked
// (WireAsk), the host's own and every granted one go to all as WireBorn with the save key, and a client's cut is refused
// on its copy and asked (WireCut). The host judges each ask per sender: alive, the wire or the ends here, the reach, and
// for a draw the wire tool in the sender's hand (a cut is anyone's). A joiner gets every wire drawn in the host's world
// and every cut of this session at its world-ready. The circuit a wire carries still runs on each machine by itself.

#pragma once

#include "coop/props/wire_sync_types.h"  // Why, Counts

#include <cstdint>

namespace coop::net {
class Session;
struct WireAskPayload;
struct WireBornPayload;
struct WireCutPayload;
}  // namespace coop::net

namespace coop::wire_sync {

void Install(coop::net::Session* session);
void Tick();  // HOST: the waiting asks served

// Every receive below takes the sender's slot; each checks it and every ranged field before it uses any.
void OnAsk(int senderSlot, const coop::net::WireAskPayload& p);
void OnBorn(int senderSlot, const coop::net::WireBornPayload& p);
void OnCut(int senderSlot, const coop::net::WireCutPayload& p);

// HOST: the joiner `slot`'s world is ready: the keys cut this session, and every wire that stands.
void SendJoinSnapshotForSlot(int slot);

Counts Read();

void OnDisconnect();

}  // namespace coop::wire_sync
