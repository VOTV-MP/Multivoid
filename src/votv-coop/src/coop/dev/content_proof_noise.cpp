// coop/dev/content_proof_noise.cpp -- the dense board of the content drill's budget proof (content_dense_boards, see
// content_proof_detail.h): a PNG of random pixels, which no encoder can shrink, so the board's capture is as large as the
// layout lets it be (about 522,284 B for the 486x268 board the game's encoder writes). The bytes are deflate STORED blocks:
// no compressor runs, so what the board holds afterwards is exactly the noise.

#include "content_proof_detail.h"

#include "coop/net/crc32.h"

#include <cstddef>

namespace coop::dev::content_proof::detail {
namespace {

constexpr uint8_t kSignature[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
constexpr size_t kStoredBlockMax = 65535;   // the most one stored deflate block carries

void PutBe32(std::vector<uint8_t>& to, uint32_t v) {
    to.push_back(static_cast<uint8_t>(v >> 24));
    to.push_back(static_cast<uint8_t>(v >> 16));
    to.push_back(static_cast<uint8_t>(v >> 8));
    to.push_back(static_cast<uint8_t>(v));
}

// One chunk: length, the type and data, and the CRC of those two.
void PutChunk(std::vector<uint8_t>& to, const char (&type)[5], const std::vector<uint8_t>& data) {
    PutBe32(to, static_cast<uint32_t>(data.size()));
    std::vector<uint8_t> body(type, type + 4);
    body.insert(body.end(), data.begin(), data.end());
    to.insert(to.end(), body.begin(), body.end());
    PutBe32(to, coop::net::Crc32(body.data(), body.size()));
}

uint32_t Adler32(const std::vector<uint8_t>& bytes) {
    uint32_t a = 1, b = 0;
    for (const uint8_t v : bytes) {
        a = (a + v) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

}  // namespace

bool NoisePng(int w, int h, uint32_t seed, std::vector<uint8_t>& out) {
    if (w <= 0 || h <= 0) return false;
    // The scanlines: a filter byte of 0 and w RGBA pixels of noise, each row.
    std::vector<uint8_t> raw;
    raw.reserve(static_cast<size_t>(h) * (1 + static_cast<size_t>(w) * 4));
    uint32_t rng = seed * 2654435761u + 0x9E3779B9u;
    for (int y = 0; y < h; ++y) {
        raw.push_back(0);
        for (int i = 0; i < w * 4; ++i) {
            rng = rng * 1664525u + 1013904223u;
            raw.push_back(static_cast<uint8_t>(rng >> 24));
        }
    }
    // The zlib stream: the header, the stored blocks, the Adler-32 of the raw bytes.
    std::vector<uint8_t> z = {0x78, 0x01};
    for (size_t pos = 0; pos < raw.size();) {
        const size_t n = raw.size() - pos < kStoredBlockMax ? raw.size() - pos : kStoredBlockMax;
        const bool last = pos + n == raw.size();
        z.push_back(last ? 1 : 0);
        z.push_back(static_cast<uint8_t>(n & 0xFF));
        z.push_back(static_cast<uint8_t>(n >> 8));
        z.push_back(static_cast<uint8_t>(~n & 0xFF));
        z.push_back(static_cast<uint8_t>((~n >> 8) & 0xFF));
        z.insert(z.end(), raw.begin() + static_cast<std::ptrdiff_t>(pos), raw.begin() + static_cast<std::ptrdiff_t>(pos + n));
        pos += n;
    }
    PutBe32(z, Adler32(raw));

    std::vector<uint8_t> ihdr;
    PutBe32(ihdr, static_cast<uint32_t>(w));
    PutBe32(ihdr, static_cast<uint32_t>(h));
    ihdr.insert(ihdr.end(), {8, 6, 0, 0, 0});   // 8-bit RGBA, no interlace
    out.assign(kSignature, kSignature + sizeof(kSignature));
    PutChunk(out, "IHDR", ihdr);
    PutChunk(out, "IDAT", z);
    PutChunk(out, "IEND", {});
    return true;
}

}  // namespace coop::dev::content_proof::detail
