// coop/object_content/kinds/custom_picture.h -- the custom picture kind of the object-content lane: the bytes of a picture
// the host shows from its own files (a frame, a poster, a rug, a flag), sent to a client that lacks it. The host names a
// picture by the SHA-256 of its bytes; a client asks for the ids it lacks (a Want), is sent each one, checks the bytes against
// the id it asked for, decodes them on the bulk worker and keeps the texture in a store that the game's own picture lists
// point at. A client never applies a stream it did not ask for.
//
// Files: custom_picture.cpp (the adapter the lane calls, the lifecycle), custom_picture_names.cpp (a piece's picture name),
// custom_picture_rows.cpp (the host's picture table as a client holds it), custom_picture_want.cpp (the asks a client has
// outstanding, and the host's answers), custom_picture_store.cpp (the textures a client holds), custom_picture_gate.cpp (the
// client's paint gate), custom_picture_host.cpp (what the host encoded and announced), custom_picture_detail.h (what they share).

#pragma once

#include "coop/net/bulk/picture_encode.h"
#include "coop/object_content/content_adapter.h"

#include <cstddef>
#include <cstdint>
#include <functional>

namespace coop::net {
struct PictureIdPayload;
struct PictureWantPayload;
struct PictureDenyPayload;
}  // namespace coop::net

namespace coop::object_content::custom_picture {

// The kind's number in the picture meta.
inline constexpr Kind kKind = 4;

// The ceilings a client takes of this kind, which the offer window's tooltip says: the most pictures it holds at once, and the
// most bytes one is on the wire (the host's encoder keeps under it).
inline constexpr size_t kMaxHeldPictures = 32;
inline constexpr size_t kMaxPictureBytes = coop::net::bulk::kEncodeMaxBytes;

// Once at boot, from the lane's Install: the adapter. A host sends this kind nothing and a client admits only what it asked for.
void Install();

// Each game tick, from the lane's Tick: the refusals the net thread counted are said, once per window.
void Tick(uint64_t nowMs);

// The kind's pure cases, run by the lane's boot selftest: `check(ok, what)` is called once per case.
void SelfTest(const std::function<void(bool, const char*)>& check);

// The world the pictures named is gone: what this peer asked for and held of them goes, and so does the host's table.
void OnWorldChange();

// CLIENT, from the dispatcher: one row of the host's picture table (PictureId), its length checked. The row's own rules
// (list, name, size, the table's cap and the id's first 8 bytes) are judged here; a row that breaks one is refused, tallied.
void OnPictureId(const coop::net::PictureIdPayload& p);

// HOST, from the dispatcher: slot `slot` asks for the picture of an id (PictureWant), its length checked. It is answered from
// the host's cache, two streams at a time, or refused and tallied (want.h's rules in custom_picture_want.cpp).
void OnPictureWant(int slot, const coop::net::PictureWantPayload& p);

// CLIENT, from the dispatcher: the host will not answer a Want (PictureDeny), its length and reason checked. The ask for the id ends
// (the outstanding count drops) and the id leaves the Want queue; the id stays named, so a later paint may ask again. A denial of an
// id this client has no unstarted ask for is dropped and tallied.
void OnPictureDeny(const coop::net::PictureDenyPayload& p);

// From the dispatcher: a picture message that came the wrong way (a PictureId from a client, a Want or a denial to the wrong
// side), at the wrong length or with an unknown reason. It is dropped and counted in the lane's tally, said once per window,
// never a log line per message. `why` is a static string; `senderSlot` is the sender's.
void NoteWireRefusal(int senderSlot, const char* why);

// HOST: the slot left: what it was owed and what it was sent go.
void OnPeerLeft(int slot);

// HOST: the slot's world is ready: it is sent the picture table (a PictureId row for each picture the host has announced).
void OnPeerWorldReady(int slot);

}  // namespace coop::object_content::custom_picture
