// coop/custom_picture/custom_picture.h -- the custom picture kind: the bytes of a picture the host shows from its own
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

namespace coop::custom_picture {

// The ceilings a client takes of this kind, which the offer window's tooltip says: the most pictures it holds at once, and the
// most bytes one is on the wire (the host's encoder keeps under it).
inline constexpr size_t kMaxHeldPictures = 32;
inline constexpr size_t kMaxPictureBytes = coop::net::bulk::kEncodeMaxBytes;

// Once at boot: what the kind registers with coop/content_fetch, the content policy and coop/content_policy/content_lanes
// (its tick, its joiner's rows and its PictureId message).
void Install();

// The kind's pure cases, at boot. Runs once; true when every check passed.
bool RunSelftest();

// The world the pictures named is gone: what this peer held of them goes, and so does the host's table.
void OnWorldChange();

}  // namespace coop::custom_picture
