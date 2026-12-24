// coop/printer_model/model_png.cpp -- see coop/printer_model/model_png.h.

#include "coop/printer_model/model_png.h"

#include "coop/net/bulk/picture_encode.h"  // BoxDownscale
#include "coop/net/crc32.h"
#include "coop/object_content/formats/png_decode.h"  // UnfilterRow

#include "miniz.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <new>
#include <utility>

namespace coop::printer_model {
namespace {

constexpr uint8_t kSignature[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
constexpr size_t kChunkOverhead = 12;  // length, type and CRC around the data
constexpr uint32_t kIhdrBytes = 13;
enum Colour : uint8_t { kGrey = 0, kRgb = 2, kPalette = 3, kGreyAlpha = 4, kRgba = 6 };

uint32_t Be32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) | (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}

bool IsType(const uint8_t* type, const char (&name)[5]) { return std::memcmp(type, name, 4) == 0; }

struct Header {
    uint32_t width = 0, height = 0;
    uint8_t depth = 0, colour = 0, interlace = 0;

    uint32_t Channels() const { return colour == kRgb ? 3 : colour == kGreyAlpha ? 2 : colour == kRgba ? 4 : 1; }
};

// What turns a sample into a colour: the palette, and tRNS's alphas or its one transparent colour.
struct Colours {
    uint8_t palette[256][4] = {};
    uint32_t entries = 0;
    bool keyed = false;
    uint16_t key[3] = {};
};

Refusal ReadHeader(const uint8_t* d, Header& h) {
    h.width = Be32(d);
    h.height = Be32(d + 4);
    h.depth = d[8];
    h.colour = d[9];
    h.interlace = d[12];
    if (d[10] != 0 || d[11] != 0 || h.interlace > 1) return Refusal::BadHeader;
    const bool low = h.depth == 1 || h.depth == 2 || h.depth == 4, wide = h.depth == 8 || h.depth == 16;
    const bool known = (h.colour == kGrey && (low || wide)) || (h.colour == kPalette && (low || h.depth == 8)) ||
                       ((h.colour == kRgb || h.colour == kGreyAlpha || h.colour == kRgba) && wide);
    if (!known) return Refusal::BadHeader;
    if (h.width < 1 || h.height < 1 || h.width > kSourceMaxSide || h.height > kSourceMaxSide) return Refusal::ImageSize;
    return static_cast<uint64_t>(h.width) * h.height > kSourceMaxPixels ? Refusal::ImageSize : Refusal::None;
}

Refusal ReadPalette(const Header& h, const uint8_t* d, uint32_t len, Colours& c) {
    if (h.colour == kGrey || h.colour == kGreyAlpha || c.entries || c.keyed) return Refusal::BadPalette;
    if (!len || len % 3 || len / 3 > 256) return Refusal::BadPalette;
    if (h.colour != kPalette) return Refusal::None;  // a suggestion beside true colour
    c.entries = len / 3;
    if (c.entries > (1u << h.depth)) return Refusal::BadPalette;
    for (uint32_t i = 0; i < c.entries; ++i) {
        std::memcpy(c.palette[i], d + i * 3, 3);
        c.palette[i][3] = 255;
    }
    return Refusal::None;
}

Refusal ReadTransparency(const Header& h, const uint8_t* d, uint32_t len, Colours& c) {
    if (c.keyed) return Refusal::BadChunk;
    c.keyed = true;
    if (h.colour == kPalette) {
        if (!c.entries || len > c.entries) return Refusal::BadPalette;
        for (uint32_t i = 0; i < len; ++i) c.palette[i][3] = d[i];
        return Refusal::None;
    }
    const uint32_t samples = h.colour == kGrey ? 1 : h.colour == kRgb ? 3 : 0;
    if (!samples || len != samples * 2) return Refusal::BadChunk;
    for (uint32_t i = 0; i < samples; ++i) c.key[i] = static_cast<uint16_t>((d[i * 2] << 8) | d[i * 2 + 1]);
    return Refusal::None;
}

// The rows of the picture, pass by pass, as the inflater hands the bytes over.
class Rows {
public:
    Rows(const Header& h, const Colours& c, uint8_t* rgba) : h_(h), c_(c), rgba_(rgba) {
        const size_t widest = 1 + (static_cast<size_t>(h.width) * h.depth * h.Channels() + 7) / 8;
        raw_.resize(widest);
        row_.resize(widest);
        prev_.resize(widest);
        NextPass();
    }

    bool Done() const { return pass_ >= Passes(); }

    Refusal Feed(const uint8_t* bytes, size_t n) {
        while (n) {
            if (Done()) return Refusal::Bomb;
            const size_t take = std::min(n, 1 + stride_ - held_);
            std::memcpy(raw_.data() + held_, bytes, take);
            held_ += take;
            bytes += take;
            n -= take;
            if (held_ < 1 + stride_) break;
            const Refusal why = Row();
            if (why != Refusal::None) return why;
        }
        return Refusal::None;
    }

private:
    struct Pass {
        uint32_t x0, y0, dx, dy;
    };

    uint32_t Passes() const { return h_.interlace ? 7u : 1u; }

    Pass At(uint32_t i) const {
        static constexpr Pass kAdam7[7] = {{0, 0, 8, 8}, {4, 0, 8, 8}, {0, 4, 4, 8}, {2, 0, 4, 4},
                                           {0, 2, 2, 4}, {1, 0, 2, 2}, {0, 1, 1, 2}};
        return h_.interlace ? kAdam7[i] : Pass{0, 0, 1, 1};
    }

    // Takes up the pass at `pass_`, stepping over passes that hold no pixel of a small picture.
    void NextPass() {
        for (; pass_ < Passes(); ++pass_) {
            const Pass p = At(pass_);
            wide_ = h_.width > p.x0 ? (h_.width - p.x0 + p.dx - 1) / p.dx : 0;
            tall_ = h_.height > p.y0 ? (h_.height - p.y0 + p.dy - 1) / p.dy : 0;
            if (wide_ && tall_) break;
        }
        stride_ = (static_cast<size_t>(wide_) * h_.depth * h_.Channels() + 7) / 8;
        y_ = 0;
    }

    Refusal Row() {
        if (raw_[0] > 4) return Refusal::BadFilter;
        const size_t bpp = std::max<size_t>(1, h_.depth * h_.Channels() / 8);
        coop::object_content::formats::png_decode::UnfilterRow(raw_[0], raw_.data() + 1, row_.data(),
                                                               y_ ? prev_.data() : nullptr, stride_, bpp);
        const Pass p = At(pass_);
        uint8_t* const line = rgba_ + static_cast<size_t>(p.y0 + y_ * p.dy) * h_.width * 4;
        for (uint32_t x = 0; x < wide_; ++x) {
            const Refusal why = Pixel(x, line + static_cast<size_t>(p.x0 + x * p.dx) * 4);
            if (why != Refusal::None) return why;
        }
        row_.swap(prev_);
        held_ = 0;
        if (++y_ == tall_) {
            ++pass_;
            NextPass();
        }
        return Refusal::None;
    }

    uint16_t Sample(size_t i) const {
        if (h_.depth == 8) return row_[i];
        if (h_.depth == 16) return static_cast<uint16_t>((row_[i * 2] << 8) | row_[i * 2 + 1]);
        const size_t bit = i * h_.depth;
        return static_cast<uint16_t>((row_[bit / 8] >> (8 - h_.depth - bit % 8)) & ((1u << h_.depth) - 1));
    }

    // A sample as 8 bits.
    uint8_t Byte(uint16_t s) const {
        if (h_.depth == 16) return static_cast<uint8_t>(s >> 8);
        return static_cast<uint8_t>(s * (255u / ((1u << h_.depth) - 1)));
    }

    Refusal Pixel(uint32_t x, uint8_t* out) const {
        const size_t at = static_cast<size_t>(x) * h_.Channels();
        const uint16_t first = Sample(at);
        if (h_.colour == kPalette) {
            if (first >= c_.entries) return Refusal::BadPalette;
            std::memcpy(out, c_.palette[first], 4);
            return Refusal::None;
        }
        if (h_.colour == kGrey || h_.colour == kGreyAlpha) {
            out[0] = out[1] = out[2] = Byte(first);
            if (h_.colour == kGreyAlpha) out[3] = Byte(Sample(at + 1));
            else out[3] = c_.keyed && first == c_.key[0] ? 0 : 255;
            return Refusal::None;
        }
        const uint16_t green = Sample(at + 1), blue = Sample(at + 2);
        out[0] = Byte(first);
        out[1] = Byte(green);
        out[2] = Byte(blue);
        if (h_.colour == kRgba) out[3] = Byte(Sample(at + 3));
        else out[3] = c_.keyed && first == c_.key[0] && green == c_.key[1] && blue == c_.key[2] ? 0 : 255;
        return Refusal::None;
    }

    const Header& h_;
    const Colours& c_;
    uint8_t* const rgba_;
    std::vector<uint8_t> raw_, row_, prev_;  // the filtered row being gathered, this row and the one above
    uint32_t pass_ = 0, wide_ = 0, tall_ = 0, y_ = 0;
    size_t stride_ = 0, held_ = 0;
};

// The one zlib stream the IDAT chunks hold, inflated through a window as each chunk arrives.
class Stream {
public:
    Stream() { tinfl_init(&inflater_); }

    Refusal Feed(const uint8_t* in, size_t n, Rows& rows) {
        if (done_) return n ? Refusal::BadStream : Refusal::None;
        for (;;) {
            size_t inBytes = n, outBytes = sizeof(window_) - at_;
            const tinfl_status status =
                tinfl_decompress(&inflater_, in, &inBytes, window_, window_ + at_, &outBytes,
                                 TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_HAS_MORE_INPUT);
            in += inBytes;
            n -= inBytes;
            const Refusal why = rows.Feed(window_ + at_, outBytes);
            if (why != Refusal::None) return why;
            at_ = (at_ + outBytes) & (sizeof(window_) - 1);
            if (status < 0) return Refusal::BadStream;
            if (status == TINFL_STATUS_DONE) {
                done_ = true;
                return n ? Refusal::BadStream : Refusal::None;
            }
            if (status == TINFL_STATUS_NEEDS_MORE_INPUT) return Refusal::None;
        }
    }

    bool Done() const { return done_; }

private:
    tinfl_decompressor inflater_;
    mz_uint8 window_[TINFL_LZ_DICT_SIZE] = {};
    size_t at_ = 0;
    bool done_ = false;
};

Refusal Decode(const uint8_t* png, size_t len, Picture& out) {
    if (!png || len < sizeof(kSignature) || std::memcmp(png, kSignature, sizeof(kSignature)) != 0) return Refusal::NotPng;
    Header h;
    auto colours = std::make_unique<Colours>();
    auto stream = std::make_unique<Stream>();
    std::unique_ptr<Rows> rows;
    bool first = true, afterIdat = false;
    size_t pos = sizeof(kSignature);
    for (;;) {
        if (len - pos < kChunkOverhead) return Refusal::BadChunk;
        const uint32_t dataLen = Be32(png + pos);
        // Compared with what is left before it is added to anything, so a 32-bit length cannot wrap.
        if (dataLen > len - pos - kChunkOverhead) return Refusal::BadChunk;
        const uint8_t* const type = png + pos + 4;
        const uint8_t* const data = type + 4;
        if (coop::net::Crc32(type, 4 + static_cast<size_t>(dataLen)) != Be32(data + dataLen)) return Refusal::BadCrc;
        pos += kChunkOverhead + dataLen;
        if (first) {
            if (!IsType(type, "IHDR") || dataLen != kIhdrBytes) return Refusal::BadChunk;
            const Refusal why = ReadHeader(data, h);
            if (why != Refusal::None) return why;
            first = false;
        } else if (IsType(type, "IDAT")) {
            if (afterIdat) return Refusal::BadChunk;  // the IDAT chunks stand together
            if (!rows) {
                if (h.colour == kPalette && !colours->entries) return Refusal::BadPalette;
                out.width = h.width;
                out.height = h.height;
                out.rgba.resize(static_cast<size_t>(h.width) * h.height * 4);
                rows = std::make_unique<Rows>(h, *colours, out.rgba.data());
            }
            const Refusal why = stream->Feed(data, dataLen, *rows);
            if (why != Refusal::None) return why;
        } else {
            afterIdat = rows != nullptr;
            if (IsType(type, "IEND")) {
                if (dataLen || !rows || pos != len) return Refusal::BadChunk;
                if (!stream->Done() || !rows->Done()) return Refusal::Short;
                return Refusal::None;
            }
            Refusal why = Refusal::None;
            if (IsType(type, "PLTE")) why = rows ? Refusal::BadChunk : ReadPalette(h, data, dataLen, *colours);
            else if (IsType(type, "tRNS")) why = rows ? Refusal::BadChunk : ReadTransparency(h, data, dataLen, *colours);
            else if (!(type[0] & 0x20)) why = Refusal::BadChunk;  // a critical chunk we do not know
            if (why != Refusal::None) return why;
        }
    }
}

}  // namespace

Refusal DecodePicture(const uint8_t* png, size_t len, Picture& out) {
    out = Picture{};
    Refusal why = Refusal::Memory;
    try {
        why = Decode(png, len, out);
    } catch (const std::bad_alloc&) {
        why = Refusal::Memory;
    }
    if (why != Refusal::None) out = Picture{};
    return why;
}

bool HalveToSide(Picture& picture, uint32_t side) {
    try {
        std::vector<uint8_t> half;
        while (picture.width > side || picture.height > side) {
            const uint32_t w = std::max(1u, picture.width / 2), h = std::max(1u, picture.height / 2);
            if (w == picture.width && h == picture.height) break;
            coop::net::bulk::BoxDownscale(picture.rgba.data(), static_cast<int32_t>(picture.width),
                                          static_cast<int32_t>(picture.height), static_cast<int32_t>(w),
                                          static_cast<int32_t>(h), half);
            picture.rgba.swap(half);
            picture.width = w;
            picture.height = h;
        }
        return true;
    } catch (const std::bad_alloc&) {
        return false;
    }
}

bool EncodePicture(const Picture& picture, std::vector<uint8_t>& png) {
    png.clear();
    if (!picture.width || !picture.height ||
        picture.rgba.size() != static_cast<size_t>(picture.width) * picture.height * 4)
        return false;
    size_t len = 0;
    void* const made = tdefl_write_image_to_png_file_in_memory_ex(picture.rgba.data(), static_cast<int>(picture.width),
                                                                  static_cast<int>(picture.height), 4, &len,
                                                                  MZ_BEST_SPEED, MZ_FALSE);
    if (!made) return false;
    bool ok = true;
    try {
        png.assign(static_cast<const uint8_t*>(made), static_cast<const uint8_t*>(made) + len);
    } catch (const std::bad_alloc&) {
        ok = false;
    }
    mz_free(made);
    return ok;
}

}  // namespace coop::printer_model
