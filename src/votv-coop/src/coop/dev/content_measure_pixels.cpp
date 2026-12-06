// coop/dev/content_measure_pixels.cpp -- the measure drill's pixel comparison: a PNG's type, and the count of pixels that differ
// between two readbacks of a render target.
//
// A readback is the PNG LowEntry's encoder writes; it is decoded by the bounded decode the receive path uses
// (coop/object_content/formats/png_decode), then compared in RGBA.

#include "content_measure_detail.h"

#include "coop/object_content/formats/png_decode.h"

#include <cstdlib>
#include <cstring>

namespace coop::dev::content_measure::detail {

const char* EncodingOf(const std::vector<uint8_t>& file) {
    static const uint8_t kPng[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (file.size() >= 8 && std::memcmp(file.data(), kPng, 8) == 0) return "png";
    if (file.size() >= 2 && file[0] == 0xFF && file[1] == 0xD8) return "jpeg";
    if (file.size() >= 2 && file[0] == 'B' && file[1] == 'M') return "bmp";
    return "unknown";
}

PixelDiff Compare(const ue_wrap::whiteboard_draw::Image& a, const ue_wrap::whiteboard_draw::Image& b) {
    namespace PD = coop::object_content::formats::png_decode;
    PixelDiff r;
    if (a.bytes.empty() || b.bytes.empty()) { r.why = "no render-target readback resolves"; return r; }
    PD::Image da, db;
    const PD::Refusal refusedA = PD::Decode(a.bytes.data(), a.bytes.size(), da);
    if (refusedA != PD::Refusal::None) { r.why = PD::RefusalName(refusedA); return r; }
    const PD::Refusal refusedB = PD::Decode(b.bytes.data(), b.bytes.size(), db);
    if (refusedB != PD::Refusal::None) { r.why = PD::RefusalName(refusedB); return r; }
    if (da.width != db.width || da.height != db.height) { r.why = "the two readbacks are not the same size"; return r; }
    const uint8_t *pa = da.rgba.data(), *pb = db.rgba.data();
    const size_t n = da.rgba.size();
    for (size_t i = 0; i + 4 <= n; i += 4) {
        bool differs = false;
        for (size_t c = 0; c < 4; ++c) {
            const int d = std::abs(static_cast<int>(pa[i + c]) - static_cast<int>(pb[i + c]));
            if (d > 0) differs = true;
            if (d > r.maxDelta) r.maxDelta = d;
        }
        if (differs) ++r.px;
    }
    r.ok = true;
    return r;
}

}  // namespace coop::dev::content_measure::detail
