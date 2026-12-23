// coop/object_content/kinds/custom_picture.h -- the custom picture kind: the bytes of a picture the host shows from its own
// files (a frame, a poster, a rug, a flag), given to a client that lacks it. The host names a picture by the SHA-256 of its
// bytes; a client asks for the ids it lacks through coop/content_fetch, which compares the hash, and this kind checks and
// decodes the bytes on the bulk worker and keeps the texture in a store that the game's own picture lists point at.
//
// Files: custom_picture.cpp (what it registers with content_fetch, the lifecycle), custom_picture_names.cpp (a piece's picture
// name), custom_picture_rows.cpp (the host's picture table as a client holds it), custom_picture_store.cpp (the textures a
// client holds), custom_picture_gate.cpp (the client's paint gate), custom_picture_host.cpp (what the host encoded and
// announced), custom_picture_detail.h (what they share).

#pragma once

#include "coop/net/bulk/picture_encode.h"

#include <cstddef>
#include <cstdint>
#include <functional>

namespace coop::net {
struct PictureIdPayload;
}  // namespace coop::net

namespace coop::object_content::custom_picture {

// The ceilings a client takes of this kind, which the offer window's tooltip says: the most pictures it holds at once, and the
// most bytes one is on the wire (the host's encoder keeps under it).
inline constexpr size_t kMaxHeldPictures = 32;
inline constexpr size_t kMaxPictureBytes = coop::net::bulk::kEncodeMaxBytes;

// Once at boot, from the lane's Install: what the kind registers with coop/content_fetch and the content policy.
void Install();

// Each game tick, from the lane's Tick: the gate's repaints, the host's picture work and the tally.
void Tick();

// The kind's pure cases, run by the lane's boot selftest: `check(ok, what)` is called once per case.
void SelfTest(const std::function<void(bool, const char*)>& check);

// The world the pictures named is gone: what this peer held of them goes, and so does the host's table.
void OnWorldChange();

// CLIENT, from the dispatcher: one row of the host's picture table (PictureId), its length checked. The row's own rules
// (list, name, size, the table's cap and the id's first 8 bytes) are judged here; a row that breaks one is refused, tallied.
void OnPictureId(const coop::net::PictureIdPayload& p);

// From the dispatcher: a PictureId that came from a client or at the wrong length. It is dropped and counted in the kind's
// tally, said once per window. `why` is a static string; `senderSlot` is the sender's.
void NoteWireRefusal(int senderSlot, const char* why);

// HOST: the slot's world is ready: it is sent the picture table (a PictureId row for each picture the host has announced).
void OnPeerWorldReady(int slot);

}  // namespace coop::object_content::custom_picture
