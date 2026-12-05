// coop/object_content/formats/png.h -- the structure walk of a PNG picture, pinned to the layout the game's own encoder
// writes (LowEntry's TextureRenderTarget2DToBytes of a render target, measured: exactly an IHDR of 13 bytes, IDAT chunks,
// and an IEND; 8-bit RGBA, no interlace, no ancillary chunk, the same bytes at any quality). The walk runs on the bulk
// worker BEFORE anything decodes the bytes, on every role: on a client it is a crash guard on the host's own picture, on the
// host it is the allow-list a hostile sender's picture must pass. Pure: no engine object, any thread.

#pragma once

#include "coop/object_content/content_adapter.h"

#include <cstddef>
#include <cstdint>

namespace coop::object_content::formats {

// Ok only for a PNG that is the signature, an IHDR first (13 bytes; 8-bit, colour type 6, compression and filter method 0,
// no interlace), one or more IDAT whose total is within `facts.boundBytes`, and an IEND last with nothing after it, every
// chunk's length within the bytes that remain (compared before any add, so a 32-bit length cannot wrap) and its CRC right.
// Grammar: bytes that are not that structure at all. AllowList: a well-formed piece the pinned layout does not allow (an
// ancillary or second IHDR chunk, another bit depth, an interlaced image, IDAT past the bound). Dimensions: the IHDR's size
// is not `facts.width` x `facts.height`; facts of 0 x 0 are a size this peer does not know, and the size is not compared.
FormatResult WalkPng(const uint8_t* bytes, size_t len, const ObjectFacts& facts);

}  // namespace coop::object_content::formats
