// coop/world/whiteboard_sync.h -- a whiteboard's picture is the world's, on every peer.
//
// A stroke on a board ends with prop_whiteboard_C::Release, and the game serializes the finished board through
// whiteboard_C::TextureToString (a base64 picture) and puts one back through stringToTexture. This lane carries that
// picture: the drawing peer sends it to the host, the host applies it to its own board and sends it to every other peer,
// and a joiner is sent each board's picture at its world-ready. Erasing and a full clear are strokes too, so they cross
// the same way. One picture per finished stroke, coalesced; a large board that does not fit the wire is refused once and
// named in the log. The host takes a client's picture only from a body within reach of the board, at most ten a second,
// and answers a refused one with its own. A picture that arrives while this peer is drawing on the board waits for the
// stroke to end, and is dropped when that stroke is sent: the last finished picture is every peer's. Game thread.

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

enum class Count : uint8_t { Sent, Applied, Refused, JoinSent, kCount };

}  // namespace coop::whiteboard_sync
