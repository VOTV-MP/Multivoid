// coop/world/whiteboard_sync.h -- a whiteboard's picture is the world's, on every peer.
//
// The game serializes a board through whiteboard_C::TextureToString (base64) and puts one back through stringToTexture.
// This lane sends that picture when a stroke ends (the surface's initDraw(false), a wiper's too), the only way a player
// changes a board: one picture per stroke, on no timer. The host owns each board's picture and its revision, one more
// for each change it takes. A client's picture names the revision it was drawn on; the host takes it only from a body
// within reach, at most ten a second, on its current revision and while it is not drawing on that board itself, and
// sends it on with the new revision. A refused one is answered with the host's picture and revision, which the sender's
// board takes. A joiner gets each board's picture and revision at its world-ready. A host picture reaching a client
// mid-stroke waits for the stroke to end and is dropped when that stroke is sent. Game thread.

#pragma once

#include <cstdint>
#include <string>

namespace coop::net {
class Session;
struct BlobChunkPayload;
}

namespace coop::whiteboard_sync {

// Keep the session. Called on every net_pump tick (a retry pump): it resets nothing.
void Install(coop::net::Session* session);

// Per gameplay tick: the board list, the stroke trigger's dirty marks, and the sends.
void Tick();

// One part of a board picture. `senderSlot` is the peer that sent it; the lane reassembles (and inflates) the blob.
void OnChunk(const coop::net::BlobChunkPayload& chunk, int senderSlot);

// HOST: slot `slot`'s world is up: every board's picture, to it alone.
void OnPeerWorldReady(int slot);

// HOST: slot `slot` left: its half-sent pictures and its rate are dropped.
void OnPeerLeftSlot(int slot);

void OnDisconnect();

// The drill's door: the host's join answer for one slot, and the counters it asserts on.
void ForceJoinAnswer(int slot);
uint64_t SentCount();
uint64_t AppliedCount();
bool SlotReady(int slot);

enum class Count : uint8_t { Sent, Applied, Refused, JoinSent, Stale, kCount };

}  // namespace coop::whiteboard_sync
