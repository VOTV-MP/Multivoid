// coop/printer_model/model_png.h -- the pictures of a printer model on the host: a PNG as people have them, read; halved
// down a ladder of sizes; written in the pinned layout (coop/object_content/formats/png.h) a model file carries.
//
// The reader takes colour types 0, 2, 3, 4 and 6 at every bit depth the type has, Adam7 included, honours PLTE and tRNS,
// and skips other ancillary chunks; every chunk's CRC is checked. It inflates as it reads, so beside the output it holds
// two scanlines. A 16-bit sample keeps its high byte. Never throws. Pure: no engine object, any thread.

#pragma once

#include "coop/printer_model/model_refusal.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace coop::printer_model {

inline constexpr uint32_t kSourceMaxSide = 8192;
inline constexpr uint64_t kSourceMaxPixels = 64u * 1024u * 1024u;
// The sides a model's textures step down through until its file and its pixel sum fit.
inline constexpr uint32_t kSideLadder[] = {2048, 1024, 512};

struct Picture {
    uint32_t width = 0, height = 0;
    std::vector<uint8_t> rgba;  // width * height * 4, rows top to bottom
};

// `out` is empty unless the answer is None.
Refusal DecodePicture(const uint8_t* png, size_t len, Picture& out);

// Halves both sides with a box filter until neither is over `side`; a side of 1 stays 1. False when an allocation failed.
bool HalveToSide(Picture& picture, uint32_t side);

// `picture` as an 8-bit RGBA PNG of IHDR, IDAT and IEND at a fast deflate level. False when it could not be made.
bool EncodePicture(const Picture& picture, std::vector<uint8_t>& png);

}  // namespace coop::printer_model
