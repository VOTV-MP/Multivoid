// coop/object_content/formats/jpeg.cpp -- see coop/object_content/formats/jpeg.h.

#include "coop/object_content/formats/jpeg.h"

namespace coop::object_content::formats {
namespace {

constexpr uint8_t kMarkerPrefix = 0xFF;
constexpr uint8_t kSoi = 0xD8, kEoi = 0xD9, kApp0 = 0xE0, kDqt = 0xDB, kDht = 0xC4, kDri = 0xDD, kSof0 = 0xC0, kSos = 0xDA;
constexpr size_t kComponents = 3;          // the encoder writes YCbCr
constexpr size_t kSofBytes = 2 + 6 + 3 * kComponents;   // length, precision, height, width, count, the components
constexpr size_t kSosBytes = 2 + 1 + 2 * kComponents + 3; // length, count, the components, spectral start and end, approximation

uint32_t Be16(const uint8_t* p) { return (static_cast<uint32_t>(p[0]) << 8) | p[1]; }

bool IsRestart(uint8_t m) { return m >= 0xD0 && m <= 0xD7; }

// The entropy-coded data from `pos`: stuffed zeros and restarts, then EOI exactly at the end of the picture.
FormatResult WalkScan(const uint8_t* bytes, size_t len, size_t pos) {
    while (pos < len) {
        if (bytes[pos] != kMarkerPrefix) {
            ++pos;
            continue;
        }
        if (pos + 1 >= len) return FormatResult::Grammar;
        const uint8_t m = bytes[pos + 1];
        if (m == 0x00 || IsRestart(m)) {
            pos += 2;
            continue;
        }
        if (m == kEoi) return pos + 2 == len ? FormatResult::Ok : FormatResult::Grammar;
        return FormatResult::Grammar;   // a baseline picture of one scan has no other marker inside it
    }
    return FormatResult::Grammar;   // cut short: no EOI
}

}  // namespace

FormatResult WalkJpeg(const uint8_t* bytes, size_t len, const ObjectFacts& facts) {
    if (!bytes || len < 4 || bytes[0] != kMarkerPrefix || bytes[1] != kSoi) return FormatResult::Grammar;
    if (len > facts.boundBytes) return FormatResult::AllowList;
    size_t pos = 2;   // never past len: each step adds a length that was checked against what remains
    bool first = true, sawSof = false, sawDqt = false, sawDht = false;
    for (;;) {
        if (len - pos < 4 || bytes[pos] != kMarkerPrefix) return FormatResult::Grammar;
        const uint8_t marker = bytes[pos + 1];
        const size_t segLen = Be16(bytes + pos + 2);   // counts its own two bytes, not the marker
        if (segLen < 2 || segLen > len - pos - 2) return FormatResult::Grammar;
        const uint8_t* const seg = bytes + pos + 4;    // the segment's data, segLen - 2 bytes
        const size_t dataLen = segLen - 2;
        switch (marker) {
        case kApp0:
            // JFIF, once, and only as the first segment: the one APPn the encoder writes.
            if (!first || dataLen < 5 || seg[0] != 'J' || seg[1] != 'F' || seg[2] != 'I' || seg[3] != 'F' || seg[4] != 0)
                return FormatResult::AllowList;
            break;
        case kDqt:
            sawDqt = true;
            break;
        case kDht:
            sawDht = true;
            break;
        case kDri:
            if (segLen != 4) return FormatResult::Grammar;
            break;
        case kSof0: {
            if (sawSof || segLen != kSofBytes) return sawSof ? FormatResult::Grammar : FormatResult::AllowList;
            if (seg[0] != 8 || seg[5] != kComponents) return FormatResult::AllowList;   // 8-bit samples, three components
            const uint32_t height = Be16(seg + 1), width = Be16(seg + 3);
            if ((facts.width != 0 && width != facts.width) || (facts.height != 0 && height != facts.height))
                return FormatResult::Dimensions;
            sawSof = true;
            break;
        }
        case kSos:
            if (!sawSof || !sawDqt || !sawDht || segLen != kSosBytes || seg[0] != kComponents) return FormatResult::Grammar;
            return WalkScan(bytes, len, pos + 2 + segLen);
        default:
            return FormatResult::AllowList;   // a comment, another APPn, a progressive or arithmetic frame, a marker out of place
        }
        first = false;
        pos += 2 + segLen;
    }
}

}  // namespace coop::object_content::formats
