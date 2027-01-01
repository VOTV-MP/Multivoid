// coop/photo/album_sync.h -- the laptop's photo album is one for every player. A picture anybody takes stands in
// everybody's album under one number and in the host's save, a deleted one is gone for all, and a print shows the same
// picture to everyone. The whole of it: docs/photos.md.
//
// This is each peer's own half: it learns what its player did from the game's own calls, sends it (coop/photo/album_send),
// writes the pictures that arrive and applies the words about them. The host's judging of a guest's is coop/photo/album_host.
// Sent as it happens by the game's `genPhotos`, said after every change of the album, and not by a compare on a clock.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct AlbumPayload;
}

namespace coop::album_sync {

// Registers the watches and the bulk type. Game thread, as everything below.
void Install(coop::net::Session* session);

// Reads the world's album once, writes one waiting picture, and pumps what is owed. Returns at once with nothing to do.
void Tick(coop::net::Session& session);

// A guest: the host's word (AlbumState).
void OnState(coop::net::Session& session, const coop::net::AlbumPayload& p, uint8_t senderSlot);

// The laptop was shown on its photo tab by another lane: a page left stale is built again.
void OnPhotoTabShown();

// The session or the world is over: everything is forgotten and read anew.
void OnDisconnect();

// The boot check of the album's rules (the ledger's orders, the numbers, the limits and paces).
bool RunSelftest();

}  // namespace coop::album_sync
