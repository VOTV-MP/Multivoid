// ue_wrap/engine/image_header.h -- the pixel size an encoded image names in its own header.
//
// Engine-wrapper layer (principle 7): bytes only, no engine access, callable from ANY thread. It reads the few header
// bytes of a PNG (IHDR), a BMP (info header) or a JPEG (the first start-of-frame marker) and decodes nothing, so a caller
// can bound what an image will cost to decode BEFORE it hands the bytes to the engine.

#pragma once

#include <cstddef>
#include <cstdint>

namespace ue_wrap::image_header {

// The width and height a PNG (its IHDR chunk), BMP (its 12-byte core header or a 40-byte-or-longer info header) or JPEG
// names in its header, both above zero. False for any other bytes, a header cut short, a size of zero, or a BMP header of
// another length; `w` and `h` are then unchanged.
bool PixelSize(const uint8_t* data, size_t size, int32_t& w, int32_t& h);

}  // namespace ue_wrap::image_header
