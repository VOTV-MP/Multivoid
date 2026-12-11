// ue_wrap/engine/image_header.cpp -- see ue_wrap/engine/image_header.h.

#include "ue_wrap/engine/image_header.h"

#include <cstring>

namespace ue_wrap::image_header {
namespace {

uint32_t Be32(const uint8_t* p) { return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3]; }
uint32_t Le32(const uint8_t* p) { return (uint32_t(p[3]) << 24) | (uint32_t(p[2]) << 16) | (uint32_t(p[1]) << 8) | p[0]; }
uint32_t Be16(const uint8_t* p) { return (uint32_t(p[0]) << 8) | p[1]; }
uint32_t Le16(const uint8_t* p) { return (uint32_t(p[1]) << 8) | p[0]; }

}  // namespace

bool PixelSize(const uint8_t* b, size_t n, int32_t& w, int32_t& h) {
    if (!b) return false;
    static const uint8_t kPng[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    // A PNG's first chunk is IHDR (13 bytes of data), whose width and height follow its type.
    if (n >= 24 && std::memcmp(b, kPng, 8) == 0 && Be32(&b[8]) == 13 && std::memcmp(&b[12], "IHDR", 4) == 0) {
        const uint32_t pw = Be32(&b[16]);
        const uint32_t ph = Be32(&b[20]);
        if (pw == 0 || ph == 0 || pw > 0x7FFFFFFFu || ph > 0x7FFFFFFFu) return false;
        w = static_cast<int32_t>(pw);
        h = static_cast<int32_t>(ph);
        return true;
    }
    if (n >= 22 && b[0] == 'B' && b[1] == 'M') {
        // The DIB header follows the 14-byte file header and starts with its own size. The 12-byte OS/2 core header holds
        // 16-bit unsigned width and height; the 40-byte info header and every later one hold 32-bit signed ones, and a
        // top-down image stores a negative height. Any other size is refused.
        const uint32_t dib = Le32(&b[14]);
        if (dib == 12) {
            const uint32_t cw = Le16(&b[18]);
            const uint32_t ch = Le16(&b[20]);
            if (cw == 0 || ch == 0) return false;
            w = static_cast<int32_t>(cw);
            h = static_cast<int32_t>(ch);
            return true;
        }
        if (dib < 40 || n < 26) return false;
        const int32_t bw = static_cast<int32_t>(Le32(&b[18]));
        const int32_t rawH = static_cast<int32_t>(Le32(&b[22]));
        // INT_MIN has no positive twin.
        if (bw <= 0 || rawH == 0 || rawH == INT32_MIN) return false;
        w = bw;
        h = rawH < 0 ? -rawH : rawH;
        return true;
    }
    if (n >= 4 && b[0] == 0xFF && b[1] == 0xD8) {
        size_t i = 2;
        while (i + 9 <= n) {
            if (b[i] != 0xFF) return false;
            const uint8_t m = b[i + 1];
            if (m == 0xFF) { ++i; continue; }
            const bool sof = m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC;
            if (sof) {
                const uint32_t jh = Be16(&b[i + 5]);
                const uint32_t jw = Be16(&b[i + 7]);
                if (jw == 0 || jh == 0) return false;
                w = static_cast<int32_t>(jw);
                h = static_cast<int32_t>(jh);
                return true;
            }
            i += 2 + Be16(&b[i + 2]);
        }
    }
    return false;
}

}  // namespace ue_wrap::image_header
