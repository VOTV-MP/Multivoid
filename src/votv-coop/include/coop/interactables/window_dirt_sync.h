// coop/interactables/window_dirt_sync.h -- the bay window's grime is the host's picture on every peer.
//
// The bay window (d_window_C) holds its grime in a render target. Its own timer (`dirtify`, every 120 s) draws a dirt
// splotch at a random place on each peer, so every peer's window got its own dirt to clean (issue 51); the dabs that
// clean it cross on their own lane (coop/interactables/window_stroke_sync), but a dab that lane cannot send (a thrown
// sponge's) and every splotch left the pictures apart. Now:
//   HOST   -- its timer's splotch runs, and crosses as a WindowSplotch (coop/interactables/window_stroke_sync). A dab
//             no message carries (a thrown sponge's, a sponge no one holds) marks its place here; once such dabs stop
//             for 1.5 s, the 128 px tiles those places touch go to every client (WindowTile), each a JPEG of that part
//             of the picture, or the whole picture (WindowImage) when they are most of the window. A joiner gets the
//             whole picture, the game's own getCode as its save holds it.
//   CLIENT -- its timer's splotch is refused. The host's picture or tile is drawn over its window inside the
//             window's own canvas session (ue_wrap/devices/window_canvas), once no dab of its own player's is in flight.
// Game thread.

#pragma once

namespace coop::net {
class Session;
struct BlobChunkPayload;
}  // namespace coop::net

namespace coop::window_dirt_sync {

void Install(coop::net::Session* session);
void Tick();

// CLIENT: a part of the host's picture (chunked).
void OnChunk(const coop::net::BlobChunkPayload& chunk, int senderPeerSlot);

// CLIENT: a part of one of the host's tiles (chunked).
void OnTileChunk(const coop::net::BlobChunkPayload& chunk, int senderPeerSlot);

// HOST: a change no message carries drew at x, y, w by h (target pixels): its tiles go out once such changes stop.
void MarkChanged(float x, float y, float w, float h);

// HOST: slot `slot`'s connect replay: the window's picture, to it alone.
void SendJoinSnapshotForSlot(int slot);

void OnDisconnect();

}  // namespace coop::window_dirt_sync
