// coop/world/ground_hose_sync.h -- a laid garden hose is the host's, and every peer has it, tied to the same faucet and
// sprinkler.
//
// A hose is laid on one peer only: it follows that peer's own player until the coil finishes it (ue_wrap/actors/
// ground_hose). So the lane carries finished hoses, as the hose's own save record, and the host's copy is the one. What
// changes a finished hose is announced by the game, and the lane takes the announcements and polls nothing: the hose's
// finish, detachSprinkler and gen (the faucet's pickup) are script_gate watches whose POST names the hose, read at the
// next drain; a hose's end is the engine's end of play (ue_wrap/engine/actor_end_play); a world change clears the lane.
// A save's hose finishing in the load and the lane's own apply are not a player's change. A send the transport refuses is
// tried again each second, the refused ones only. Adapted from Watchers of the Void's garden hose lane
// (ElvardFIC/WatchersOfTheVoid, MIT); see docs/credits.md. Game thread.

#pragma once

namespace coop::net {
class Session;
struct BlobChunkPayload;
}  // namespace coop::net

namespace coop::ground_hose_sync {

// HOST: a hose that changed is sent as a state (GroundHoseState), a hose that went as a gone. A client's finished hose
// (GroundHoseIntent, a route) is checked -- a faucet of this world, its points in the world and not too many, its sender
// standing by its end -- and laid here under the client's key, or onto the host's hose of that key; a client's removal is
// checked against its reach and the hose destroyed.
// CLIENT: the host's hose is laid on this copy, made if missing (the class loads when a state needs it), and tied to this
// world's faucet and sprinkler of the record's keys; the faucet's water, already shared, then runs it here too. A hose this
// player laid, re-laid, cut from its sprinkler or took up goes to the host, whose state answers. A hose being laid here
// is left to its player. A state whose faucet or sprinkler is not bound here yet waits and is tried on a poll of the
// waiting states alone, since nothing announces an end's birth.
void Install(coop::net::Session* session);

// The drains and the inboxes, on either role.
void Tick();

// Whether `hose` is being laid on this peer (its tick runs), which the garden hose drill waits on before it finishes a hose
// it laid by hand. Game thread.
bool WatchesLaying(void* hose);

// A client's receiver of the host's hoses.
void OnStateChunk(const coop::net::BlobChunkPayload& p, int senderSlot);

// The host's receiver of a client's hose.
void OnIntentChunk(const coop::net::BlobChunkPayload& p, int senderSlot);

// Every hose again, for a joiner.
void QueueConnectBroadcastForSlot(int slot);

void OnPeerLeftSlot(int slot);

void OnDisconnect();

}  // namespace coop::ground_hose_sync
