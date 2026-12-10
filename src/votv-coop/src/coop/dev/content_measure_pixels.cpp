// coop/dev/content_measure_pixels.cpp -- the measure drill's pixel comparison: a PNG decoded to RGBA, and the count of pixels
// that differ between two readbacks of a render target.
//
// The decoder reads what the LowEntry encoder writes: 8-bit, colour type 2 or 6, no interlacing. The IDAT stream is
// inflated by miniz (vendored, linked by coop-net) into a buffer of exactly the size the header announces, then the five
// scanline filters are undone. Chunk CRCs are not checked: the bytes come from our own process.

#include "content_measure_detail.h"

#include "miniz.h"

#include <cstdlib>
#include <cstring>

namespace coop::dev::content_measure::detail {
namespace {

constexpr uint32_t kMaxSide = 16384;   // a board is a few hundred pixels; this only bounds a corrupt header

uint32_t Be32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) | (static_cast<uint32_t>(p[2]) << 8) | p[3];
}

int Paeth(int a, int b, int c) {
    const int p = a + b - c;
    const int pa = std::abs(p - a), pb = std::abs(p - b), pc = std::abs(p - c);
    return (pa <= pb && pa <= pc) ? a : (pb <= pc ? b : c);
}

// Undoes one scanline's filter in place. `prev` is the previous row, already unfiltered, or null for the first.
bool Unfilter(uint8_t type, uint8_t* cur, const uint8_t* prev, size_t stride, size_t bpp) {
    for (size_t i = 0; i < stride; ++i) {
        const int a = i >= bpp ? cur[i - bpp] : 0;
        const int b = prev ? prev[i] : 0;
        const int c = (prev && i >= bpp) ? prev[i - bpp] : 0;
        switch (type) {
        case 0: break;
        case 1: cur[i] = static_cast<uint8_t>(cur[i] + a); break;
        case 2: cur[i] = static_cast<uint8_t>(cur[i] + b); break;
        case 3: cur[i] = static_cast<uint8_t>(cur[i] + ((a + b) >> 1)); break;
        case 4: cur[i] = static_cast<uint8_t>(cur[i] + Paeth(a, b, c)); break;
        default: return false;
        }
    }
    return true;
}

}  // namespace

const char* EncodingOf(const std::vector<uint8_t>& file) {
    static const uint8_t kPng[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (file.size() >= 8 && std::memcmp(file.data(), kPng, 8) == 0) return "png";
    if (file.size() >= 2 && file[0] == 0xFF && file[1] == 0xD8) return "jpeg";
    if (file.size() >= 2 && file[0] == 'B' && file[1] == 'M') return "bmp";
    return "unknown";
}

bool DecodePng(const std::vector<uint8_t>& file, Rgba& out, const char*& why) {
    out = Rgba{};
    if (std::strcmp(EncodingOf(file), "png") != 0) { why = "the readback is not a PNG file"; return false; }
    uint32_t w = 0, h = 0;
    uint8_t depth = 0, ctype = 0;
    std::vector<uint8_t> idat;
    size_t pos = 8;
    bool haveHeader = false, ended = false;
    while (!ended && pos + 12 <= file.size()) {
        const uint32_t len = Be32(&file[pos]);
        const uint8_t* const type = &file[pos + 4];
        if (len > file.size() - pos - 12) { why = "a PNG chunk runs past the file"; return false; }
        const uint8_t* const data = &file[pos + 8];
        if (std::memcmp(type, "IHDR", 4) == 0) {
            if (len < 13) { why = "the PNG header is short"; return false; }
            w = Be32(data);
            h = Be32(data + 4);
            depth = data[8];
            ctype = data[9];
            if (data[10] != 0 || data[11] != 0 || data[12] != 0) { why = "the PNG is interlaced or uses an unknown method"; return false; }
            haveHeader = true;
        } else if (std::memcmp(type, "IDAT", 4) == 0) {
            idat.insert(idat.end(), data, data + len);
        } else if (std::memcmp(type, "IEND", 4) == 0) {
            ended = true;
        }
        pos += 12 + static_cast<size_t>(len);
    }
    if (!haveHeader || idat.empty()) { why = "the PNG has no header or no image data"; return false; }
    if (depth != 8 || (ctype != 2 && ctype != 6)) { why = "the PNG is not 8-bit RGB or RGBA"; return false; }
    if (w == 0 || h == 0 || w > kMaxSide || h > kMaxSide) { why = "the PNG's size is out of range"; return false; }
    const size_t bpp = ctype == 6 ? 4 : 3;
    const size_t stride = static_cast<size_t>(w) * bpp;
    std::vector<uint8_t> raw((stride + 1) * h);
    mz_ulong rawLen = static_cast<mz_ulong>(raw.size());
    if (mz_uncompress(raw.data(), &rawLen, idat.data(), static_cast<mz_ulong>(idat.size())) != MZ_OK || rawLen != raw.size()) {
        why = "the PNG's image data did not inflate to the size its header announces";
        return false;
    }
    out.w = static_cast<int>(w);
    out.h = static_cast<int>(h);
    out.px.assign(static_cast<size_t>(w) * h * 4, 255);
    const uint8_t* prev = nullptr;
    for (uint32_t y = 0; y < h; ++y) {
        uint8_t* const row = &raw[y * (stride + 1)];
        if (!Unfilter(row[0], row + 1, prev, stride, bpp)) { why = "the PNG uses an unknown scanline filter"; return false; }
        uint8_t* const dst = &out.px[static_cast<size_t>(y) * w * 4];
        for (uint32_t x = 0; x < w; ++x) std::memcpy(dst + x * 4, row + 1 + x * bpp, bpp);
        prev = row + 1;
    }
    return true;
}

PixelDiff Compare(const ue_wrap::whiteboard_draw::Image& a, const ue_wrap::whiteboard_draw::Image& b) {
    PixelDiff r;
    if (a.bytes.empty() || b.bytes.empty()) { r.why = "no render-target readback resolves"; return r; }
    if (a.raw != b.raw) { r.why = "one readback is raw and the other encoded"; return r; }
    Rgba da, db;
    const uint8_t *pa = a.bytes.data(), *pb = b.bytes.data();
    size_t n = a.bytes.size();
    if (!a.raw) {
        if (!DecodePng(a.bytes, da, r.why) || !DecodePng(b.bytes, db, r.why)) return r;
        if (da.w != db.w || da.h != db.h) { r.why = "the two readbacks are not the same size"; return r; }
        pa = da.px.data();
        pb = db.px.data();
        n = da.px.size();
    } else if (a.bytes.size() != b.bytes.size()) {
        r.why = "the two readbacks are not the same size";
        return r;
    }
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
