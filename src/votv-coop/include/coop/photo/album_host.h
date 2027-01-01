// coop/photo/album_host.h -- what the host takes from a guest into the photo album, and what it owes a joiner. A guest's
// picture must stand under the guest's own number, walk as the camera's picture and begin with the host's own encoder's
// header, and the album must have room; a guest's word is taken for a picture that stands, waits or was lately emptied.
// The host's own pictures are never refused. The half every peer runs is coop/photo/album_sync.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct AlbumPayload;
}

namespace coop::album_host {

void Install(coop::net::Session* session);
void Tick();

// HOST: a guest's word (AlbumAsk).
void OnAsk(coop::net::Session& session, const coop::net::AlbumPayload& p, uint8_t senderSlot);

// HOST: the joiner is in its world: where the album ends, and what changed in it since its save was cut.
void QueueConnectBroadcastForSlot(int slot);
// HOST: the instant the joiner's save is cut, a join whose save is an older one, and a join that ended.
void CaptureJoinSnapshot(int slot);
void NoteStaleJoin(int slot);
void CancelJoinSnapshot(int slot);
// HOST: whether the cut of the joiner's save is held: from the instant it is cut until the joiner leaves or another is made.
bool HoldsCut(int slot);

void OnPeerLeft(int slot);
void OnDisconnect();

// What was refused, by cause, for a drill.
enum class Refusal : uint8_t {
    Size,        // more bytes than a guest's picture may have
    Waiting,     // too many of the sender's pictures wait to be written
    Header,      // bytes before the scan that are not the encoder's
    Pace,        // past the sender's pace
    Walk,        // not a picture of the album's size in the encoder's layout
    Number,      // not the sender's own number, or a word outside the album
    Reach,       // a number too far past the album's end
    Occupied,    // a number that holds a picture or a printed copy, or awaits a picture
    AlbumFull,
    Shape,       // a word of a wrong shape
    kCount
};
uint64_t RefusedCount(Refusal cause);

}  // namespace coop::album_host
