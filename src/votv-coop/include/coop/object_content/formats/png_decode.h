// coop/object_content/formats/png_decode.h -- a PNG picture decoded to RGBA pixels, bounded at every step so the bytes of a
// stranger can be decoded on the bulk worker. The walk (coop/object_content/formats/png.h) judges a picture's structure and
// the chunk CRCs; this reads the image data of a picture that passed it, and holds the decode to what the header announces:
//
//   - the signature, then an IHDR first (13 bytes) of 1 <= width, height <= the caller's bound, 8-bit, colour type 6 (RGBA),
//     compression and filter method 0, no interlace; then IDAT chunks and an IEND, last, with nothing after it;
//   - the IDAT bytes are ONE zlib stream (header and Adler-32 checked by the inflater) that must inflate to exactly
//     height * (1 + width * 4) bytes: the output buffer is that size and no larger, so a stream that wants more (a bomb)
//     stops there and is refused, and a stream that ends short is refused too; no input byte may be left over;
//   - every scanline's filter byte is at most 4.
//
// Pure: no engine object, no global state, any thread. Chunk CRCs are not read here (the walk reads them).

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace coop::object_content::formats::png_decode {

// The largest side of a picture, in pixels; a caller of another kind of picture names its own bound.
inline constexpr uint32_t kMaxSide = 1024;

struct Image {
    int32_t width = 0;
    int32_t height = 0;
    std::vector<uint8_t> rgba;   // width * height * 4, R, G, B, A, rows top to bottom
};

// The rule a picture broke, or None.
enum class Refusal : uint8_t {
    None,
    Signature,   // not the PNG signature
    Grammar,     // a chunk runs past the bytes, no IHDR first, no IDAT, a chunk other than IHDR, IDAT or IEND, or bytes after IEND
    Header,      // the IHDR is not the pinned layout (13 bytes; 8-bit, colour type 6, methods 0, no interlace)
    Size,        // a width or height of 0 or over the bound
    Zlib,        // the zlib header is wrong or the deflate stream is corrupt
    Adler,       // the stream's Adler-32 is wrong
    Bomb,        // the stream inflates to more than height * (1 + width * 4) bytes
    Short,       // the stream ends before height * (1 + width * 4) bytes
    Trailing,    // input bytes remain after the zlib stream's end
    Filter,      // a scanline's filter byte is over 4
    Memory,      // an allocation failed
};

// A short phrase for each rule, for a log line.
const char* RefusalName(Refusal why);

// One scanline of `stride` bytes un-filtered from `src` into `dst`; `prev` is the row above (already un-filtered) or null
// for a first row, `bpp` the whole bytes a pixel takes, at least 1. The filter type is at most 4 (the caller checks it).
void UnfilterRow(uint8_t type, const uint8_t* src, uint8_t* dst, const uint8_t* prev, size_t stride, size_t bpp);

// Decodes `png`, each side at most `maxSide`, into `out`. None on success; otherwise the first rule broken, with `out`
// empty.
Refusal Decode(const uint8_t* png, size_t len, Image& out, uint32_t maxSide = kMaxSide);

}  // namespace coop::object_content::formats::png_decode
