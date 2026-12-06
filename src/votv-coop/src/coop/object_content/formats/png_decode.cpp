// coop/object_content/formats/png_decode.cpp -- see coop/object_content/formats/png_decode.h.

#include "coop/object_content/formats/png_decode.h"

#include "miniz.h"

#include <cstdlib>
#include <cstring>
#include <new>
#include <utility>

namespace coop::object_content::formats::png_decode {
namespace {

constexpr uint8_t kSignature[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
constexpr size_t kChunkOverhead = 12;   // length, type and CRC around the data
constexpr uint32_t kIhdrBytes = 13;
constexpr size_t kBytesPerPixel = 4;

uint32_t Be32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) | (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}

bool IsType(const uint8_t* type, const char (&name)[5]) { return std::memcmp(type, name, 4) == 0; }

// Two bytes of header whose check bits divide by 31, no preset dictionary, and the deflate method (RFC 1950 section 2.2); the
// same three tests miniz makes (tinfl_decompress, TINFL_FLAG_PARSE_ZLIB_HEADER).
bool ZlibHeaderOk(const std::vector<uint8_t>& stream) {
    if (stream.size() < 2) return false;
    const unsigned cmf = stream[0], flg = stream[1];
    return (cmf * 256 + flg) % 31 == 0 && (flg & 0x20) == 0 && (cmf & 0x0F) == 8;
}

int Paeth(int a, int b, int c) {
    const int p = a + b - c;
    const int pa = std::abs(p - a), pb = std::abs(p - b), pc = std::abs(p - c);
    return (pa <= pb && pa <= pc) ? a : (pb <= pc ? b : c);
}

// One scanline un-filtered from `src` into `dst`; `prev` is the row above (already un-filtered) or null for the first row.
// The filter type is at most 4 (checked by the caller).
void Unfilter(uint8_t type, const uint8_t* src, uint8_t* dst, const uint8_t* prev, size_t stride) {
    constexpr size_t bpp = kBytesPerPixel;
    switch (type) {
    case 0:
        std::memcpy(dst, src, stride);
        break;
    case 1:
        for (size_t i = 0; i < stride; ++i) dst[i] = static_cast<uint8_t>(src[i] + (i >= bpp ? dst[i - bpp] : 0));
        break;
    case 2:
        for (size_t i = 0; i < stride; ++i) dst[i] = static_cast<uint8_t>(src[i] + (prev ? prev[i] : 0));
        break;
    case 3:
        for (size_t i = 0; i < stride; ++i) {
            const int a = i >= bpp ? dst[i - bpp] : 0, b = prev ? prev[i] : 0;
            dst[i] = static_cast<uint8_t>(src[i] + ((a + b) >> 1));
        }
        break;
    default:
        for (size_t i = 0; i < stride; ++i) {
            const int a = i >= bpp ? dst[i - bpp] : 0, b = prev ? prev[i] : 0, c = (prev && i >= bpp) ? prev[i - bpp] : 0;
            dst[i] = static_cast<uint8_t>(src[i] + Paeth(a, b, c));
        }
        break;
    }
}

}  // namespace

const char* RefusalName(Refusal why) {
    switch (why) {
    case Refusal::None: return "none";
    case Refusal::Signature: return "not a PNG signature";
    case Refusal::Grammar: return "the chunks are not IHDR, IDAT and IEND within the bytes";
    case Refusal::Header: return "the IHDR is not 8-bit RGBA, methods 0, no interlace";
    case Refusal::Size: return "a side of 0 or over 1024";
    case Refusal::Zlib: return "the zlib header is wrong or the deflate stream is corrupt";
    case Refusal::Adler: return "the Adler-32 is wrong";
    case Refusal::Bomb: return "the stream inflates to more than the header announces";
    case Refusal::Short: return "the stream ends before the header's size";
    case Refusal::Trailing: return "bytes remain after the zlib stream";
    case Refusal::Filter: return "a scanline's filter byte is over 4";
    case Refusal::Memory: return "an allocation failed";
    }
    return "?";
}

Refusal Decode(const uint8_t* png, size_t len, Image& out) {
    out = Image{};
    if (!png || len < sizeof(kSignature) || std::memcmp(png, kSignature, sizeof(kSignature)) != 0) return Refusal::Signature;
    size_t pos = sizeof(kSignature);
    uint32_t w = 0, h = 0;
    bool haveHeader = false, ended = false;
    std::vector<uint8_t> idat;
    try {
        while (!ended) {
            if (len - pos < kChunkOverhead) return Refusal::Grammar;
            const uint32_t dataLen = Be32(png + pos);
            const uint8_t* const type = png + pos + 4;
            // The length is compared with what remains BEFORE it is added to anything, so a 32-bit length cannot wrap.
            if (dataLen > len - pos - kChunkOverhead) return Refusal::Grammar;
            const uint8_t* const data = png + pos + 8;
            if (!haveHeader) {
                if (!IsType(type, "IHDR") || dataLen != kIhdrBytes) return Refusal::Grammar;
                w = Be32(data);
                h = Be32(data + 4);
                if (data[8] != 8 || data[9] != 6 || data[10] != 0 || data[11] != 0 || data[12] != 0) return Refusal::Header;
                if (w < 1 || h < 1 || w > kMaxSide || h > kMaxSide) return Refusal::Size;
                haveHeader = true;
                idat.reserve(len - pos);   // never more than the bytes that remain
            } else if (IsType(type, "IDAT")) {
                idat.insert(idat.end(), data, data + dataLen);
            } else if (IsType(type, "IEND")) {
                if (dataLen != 0 || idat.empty()) return Refusal::Grammar;
                if (pos + kChunkOverhead != len) return Refusal::Grammar;   // nothing after it
                ended = true;
            } else {
                return Refusal::Grammar;
            }
            pos += kChunkOverhead + dataLen;
        }

        // The stream inflates into a buffer of exactly the size the header announces, one filter byte and four bytes a pixel
        // on each row: more output than that is refused where it would be written.
        const size_t stride = static_cast<size_t>(w) * kBytesPerPixel;
        const size_t rawBytes = static_cast<size_t>(h) * (1 + stride);
        // The zlib header is judged before the output buffer (up to 4 MiB, zero-filled) exists: the inflater's own rule for it.
        if (!ZlibHeaderOk(idat)) return Refusal::Zlib;
        std::vector<uint8_t> raw(rawBytes);
        tinfl_decompressor inflater;
        tinfl_init(&inflater);
        size_t inLen = idat.size();
        size_t outLen = rawBytes;
        const tinfl_status status = tinfl_decompress(&inflater, idat.data(), &inLen, raw.data(), raw.data(), &outLen,
                                                     TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
        switch (status) {
        case TINFL_STATUS_DONE: break;
        case TINFL_STATUS_ADLER32_MISMATCH: return Refusal::Adler;
        case TINFL_STATUS_HAS_MORE_OUTPUT: return Refusal::Bomb;
        case TINFL_STATUS_NEEDS_MORE_INPUT: return Refusal::Short;
        default: return Refusal::Zlib;
        }
        if (outLen != rawBytes) return Refusal::Short;
        if (inLen != idat.size()) return Refusal::Trailing;

        for (size_t y = 0; y < h; ++y)
            if (raw[y * (1 + stride)] > 4) return Refusal::Filter;
        Image image;
        image.width = static_cast<int32_t>(w);
        image.height = static_cast<int32_t>(h);
        image.rgba.resize(static_cast<size_t>(h) * stride);
        const uint8_t* prev = nullptr;
        for (size_t y = 0; y < h; ++y) {
            const uint8_t* const row = raw.data() + y * (1 + stride);
            uint8_t* const dst = image.rgba.data() + y * stride;
            Unfilter(row[0], row + 1, dst, prev, stride);
            prev = dst;
        }
        out = std::move(image);
        return Refusal::None;
    } catch (const std::bad_alloc&) {
        out = Image{};
        return Refusal::Memory;
    }
}

}  // namespace coop::object_content::formats::png_decode
