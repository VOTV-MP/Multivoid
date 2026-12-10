// coop/object_content/formats/png.cpp -- see coop/object_content/formats/png.h.

#include "coop/object_content/formats/png.h"

#include "coop/net/crc32.h"

#include <cstring>

namespace coop::object_content::formats {
namespace {

constexpr uint8_t kSignature[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
constexpr size_t kChunkOverhead = 12;   // length, type and CRC around the data
constexpr uint32_t kIhdrBytes = 13;

uint32_t Be32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) | (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}

bool IsType(const uint8_t* type, const char (&name)[5]) { return std::memcmp(type, name, 4) == 0; }

// The IHDR's data: the pinned layout, then the object's size (unless this peer has none to hold it to: 0 x 0).
FormatResult CheckHeader(const uint8_t* d, const ObjectFacts& facts) {
    const uint32_t w = Be32(d), h = Be32(d + 4);
    const uint8_t depth = d[8], colour = d[9], compression = d[10], filter = d[11], interlace = d[12];
    if (depth != 8 || colour != 6 || compression != 0 || filter != 0 || interlace != 0) return FormatResult::AllowList;
    const bool sizeKnown = facts.width != 0 || facts.height != 0;
    if (sizeKnown && (w != facts.width || h != facts.height)) return FormatResult::Dimensions;
    return FormatResult::Ok;
}

}  // namespace

FormatResult WalkPng(const uint8_t* bytes, size_t len, const ObjectFacts& facts) {
    if (!bytes || len < sizeof(kSignature) || std::memcmp(bytes, kSignature, sizeof(kSignature)) != 0)
        return FormatResult::Grammar;
    size_t pos = sizeof(kSignature);  // never past len: each step adds a length that was checked against what remains
    bool first = true, sawIdat = false;
    uint64_t idatTotal = 0;
    for (;;) {
        if (len - pos < kChunkOverhead) return FormatResult::Grammar;  // no room for even an empty chunk: cut short
        const uint32_t dataLen = Be32(bytes + pos);
        const uint8_t* const type = bytes + pos + 4;
        // The length is compared with what remains BEFORE it is added to anything, so a 32-bit length cannot wrap.
        if (dataLen > len - pos - kChunkOverhead) return FormatResult::Grammar;
        const uint8_t* const data = bytes + pos + 8;
        if (coop::net::Crc32(type, 4 + static_cast<size_t>(dataLen)) != Be32(data + dataLen)) return FormatResult::Grammar;

        if (first) {
            if (!IsType(type, "IHDR") || dataLen != kIhdrBytes) return FormatResult::Grammar;
            const FormatResult header = CheckHeader(data, facts);
            if (header != FormatResult::Ok) return header;
            first = false;
        } else if (IsType(type, "IDAT")) {
            idatTotal += dataLen;
            if (idatTotal > facts.boundBytes) return FormatResult::AllowList;
            sawIdat = true;
        } else if (IsType(type, "IEND")) {
            if (dataLen != 0 || !sawIdat) return FormatResult::Grammar;
            return pos + kChunkOverhead == len ? FormatResult::Ok : FormatResult::Grammar;  // nothing after it
        } else {
            return FormatResult::AllowList;  // a second IHDR, or any chunk the game's encoder never writes
        }
        pos += kChunkOverhead + dataLen;
    }
}

}  // namespace coop::object_content::formats
