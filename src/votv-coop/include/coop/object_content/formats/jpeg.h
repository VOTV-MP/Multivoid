// coop/object_content/formats/jpeg.h -- the structure walk of the JPEG the game's encoder writes (LowEntry's TextureRenderTarget2DToBytes, image
// format 2): what a kind with a JPEG picture holds a stream to before anything decodes it.

#pragma once

#include "coop/object_content/content_adapter.h"

#include <cstddef>
#include <cstdint>

namespace coop::object_content::formats {

// Walks a baseline JPEG: SOI; at most one APP0 and only as the first segment, and it a JFIF; any number of DQT, DHT and DRI; one SOF0 of
// 8-bit samples and three components whose width and height are exactly `facts`' (Dimensions otherwise; a facts size of 0 is not
// checked); one SOS of three components; the entropy-coded scan, whose only markers are byte stuffing and restarts; and EOI as the
// last two bytes. A segment the game's encoder never writes (a comment, another APPn, a progressive or arithmetic frame) is AllowList, a
// picture over `facts.boundBytes` is AllowList, and anything cut, overlong or out of order is Grammar. Pure; any thread.
FormatResult WalkJpeg(const uint8_t* bytes, size_t len, const ObjectFacts& facts);

}  // namespace coop::object_content::formats
