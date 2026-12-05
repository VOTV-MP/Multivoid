// coop/dev/content_proof_forge.cpp -- the bytes a hostile client sends in the content drill's hostile_wb arms (see
// content_proof_detail.h). Each starts from a valid PNG of the board (the game's own encoding of it) and breaks ONE thing the
// lane's structure walk is pinned to, with every chunk CRC recomputed so the break is the one named and no other: the walk
// checks a chunk's CRC before its type.

#include "content_proof_detail.h"

#include "coop/net/crc32.h"

#include <cstring>

namespace coop::dev::content_proof::detail {
namespace {

constexpr size_t kSignature = 8;
constexpr size_t kOverhead = 12;   // length, type and CRC around a chunk's data

struct Chunk {
    uint8_t type[4];
    std::vector<uint8_t> data;
};

uint32_t Be32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) | (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}

void PutBe32(std::vector<uint8_t>& out, uint32_t v) {
    for (int shift = 24; shift >= 0; shift -= 8) out.push_back(static_cast<uint8_t>(v >> shift));
}

// The chunks of a PNG, in order; empty when it is not one.
std::vector<Chunk> Parse(const std::vector<uint8_t>& png) {
    std::vector<Chunk> out;
    size_t pos = kSignature;
    while (png.size() >= pos && png.size() - pos >= kOverhead) {
        const uint32_t len = Be32(png.data() + pos);
        if (len > png.size() - pos - kOverhead) return {};
        Chunk c;
        std::memcpy(c.type, png.data() + pos + 4, 4);
        c.data.assign(png.begin() + static_cast<std::ptrdiff_t>(pos + 8), png.begin() + static_cast<std::ptrdiff_t>(pos + 8 + len));
        out.push_back(std::move(c));
        pos += kOverhead + len;
    }
    return out;
}

std::vector<uint8_t> Build(const std::vector<Chunk>& chunks) {
    static const uint8_t kSig[kSignature] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    std::vector<uint8_t> out(kSig, kSig + kSignature);
    for (const Chunk& c : chunks) {
        PutBe32(out, static_cast<uint32_t>(c.data.size()));
        const size_t at = out.size();
        out.insert(out.end(), c.type, c.type + 4);
        out.insert(out.end(), c.data.begin(), c.data.end());
        PutBe32(out, coop::net::Crc32(out.data() + at, 4 + c.data.size()));
    }
    return out;
}

bool IsType(const Chunk& c, const char (&name)[5]) { return std::memcmp(c.type, name, 4) == 0; }

}  // namespace

std::vector<uint8_t> Forged(Arm arm, const std::vector<uint8_t>& base) {
    std::vector<Chunk> chunks = Parse(base);
    if (chunks.size() < 3 || !IsType(chunks.front(), "IHDR") || chunks.front().data.size() != 13) return base;
    switch (arm) {
    case Arm::Ihdr:   // one pixel wider than the board: the walk's size check
        chunks.front().data[3] = static_cast<uint8_t>(chunks.front().data[3] + 1);
        return Build(chunks);
    case Arm::Interlace:   // the interlace byte: a layout the game's encoder never writes
        chunks.front().data[12] = 1;
        return Build(chunks);
    case Arm::Trailing: {   // four bytes after the last chunk
        std::vector<uint8_t> out = Build(chunks);
        out.insert(out.end(), {0, 0, 0, 0});
        return out;
    }
    case Arm::Ancillary: {   // a tEXt chunk after the header: well formed, and one the game's encoder never writes
        Chunk text;
        std::memcpy(text.type, "tEXt", 4);
        text.data = {'m', 'v', 0, 'x'};
        chunks.insert(chunks.begin() + 1, text);
        return Build(chunks);
    }
    case Arm::Grammar: {   // the signature broken
        std::vector<uint8_t> out = Build(chunks);
        out[1] = 'X';
        return out;
    }
    case Arm::Decode: {   // the walk's layout, with image data that is not a zlib stream
        Chunk idat;
        std::memcpy(idat.type, "IDAT", 4);
        idat.data.assign(64, 0xA5);
        std::vector<Chunk> bad{chunks.front(), idat, chunks.back()};
        return Build(bad);
    }
    default:   // NonHolder, Revoked and the rest: the valid bytes
        return base;
    }
}

}  // namespace coop::dev::content_proof::detail
