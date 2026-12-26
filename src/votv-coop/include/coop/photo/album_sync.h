// coop/photo/album_sync.h -- the laptop's photo album, one for every player (docs/photos.md): a picture taken or deleted by one
// is asked of the host and sent to all, under one number, so a printed photograph shows the same picture to everybody.
//
// A number is a picture's place in the album, and the game appends. Two players may photograph at once, so each peer takes only
// numbers with `number % step == slot`, the step the host's word, padding its album with empty entries (what a deleted picture
// leaves) just before its camera appends. The host takes a client's picture only under a free number.
//
// The album is compared, not hooked: the camera's append is a plain array add at the end of a latent chain, and the laptop's
// delete writes the entry in place, so no call stands with the picture already in or out. Game thread.

#pragma once

#include "coop/net/protocol.h"

#include <cstdint>
#include <vector>

namespace coop::net { class Session; }

namespace coop::album_sync {

// Store the session, register the Album bulk type and the watches on the cameras' own appends. Idempotent.
void Install(coop::net::Session* session);

// Each game tick: a picture that arrived is put in the album, one a tick; four times a second the album is compared with
// what was last seen, and what this player's game changed is sent.
void Tick();

// HOST: the album at the cut of slot `slot`'s save, and what changed since at its world-ready.
void CaptureJoinSnapshot(int slot);
void CancelJoinSnapshot(int slot);
void QueueConnectBroadcastForSlot(int slot);

// Wire handlers: the host's word to a client, and a client's deletions to the host.
void OnState(const coop::net::BlobChunkPayload& p, int senderSlot);
void OnAsk(const coop::net::BlobChunkPayload& p, int senderSlot);

void OnDisconnectSlot(int slot);
void OnDisconnect();

// What the lane did this session, for a drill: pictures sent and put, deletions applied, pictures refused, and the step the
// numbers go by (0 until it is known).
struct Counts {
    unsigned sent = 0, put = 0, cleared = 0, refused = 0;
    int      step = 0;
};
Counts Read();

// Appends `jpeg` as a photograph this player took: under the next number of this peer's own, and sent like one. The number, or
// -1 when it did not go in.
int32_t AddOwn(const std::vector<uint8_t>& jpeg);

// [dev] A drill's own append: what the camera's watch does just before the game appends. And the drill's red: no padding, so
// two peers give one number to two pictures. Held, an arrived picture waits, so each peer can append before it sees the other's.
void DevCameraIsAsked();
void DevSetNoOwnNumbers(bool on);
void DevHoldArrivals(bool on);

}  // namespace coop::album_sync
