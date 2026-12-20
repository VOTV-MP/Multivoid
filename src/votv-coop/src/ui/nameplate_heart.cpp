// ui/nameplate_heart.cpp -- see ui/nameplate_heart.h.

#include "ui/nameplate_heart.h"

#include "ue_wrap/actors/whiteboard.h"
#include "ue_wrap/core/gc_pin.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/umg_build.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace ui::nameplate_heart {
namespace {

namespace R = ue_wrap::reflection;

constexpr int kSide = 12;

// '#' is white and opaque, anything else clear.
constexpr const char* kMap[kSide] = {
    "............",
    "............",
    "..##....##..",
    ".####..####.",
    ".#.########.",
    ".#.########.",
    ".##########.",
    "..########..",
    "...######...",
    "....####....",
    ".....##.....",
    "............",
};

uint32_t Crc32(const uint8_t* data, size_t n, uint32_t crc = 0xFFFFFFFFu) {
    for (size_t i = 0; i < n; ++i) {
        crc ^= data[i];
        for (int k = 0; k < 8; ++k) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return crc;
}

void PutU32(std::vector<uint8_t>& out, uint32_t v) {
    for (int s = 24; s >= 0; s -= 8) out.push_back(static_cast<uint8_t>(v >> s));
}

// One PNG chunk: length, type, data, and the CRC of type and data.
void PutChunk(std::vector<uint8_t>& out, const char type[4], const std::vector<uint8_t>& data) {
    PutU32(out, static_cast<uint32_t>(data.size()));
    std::vector<uint8_t> body(type, type + 4);
    body.insert(body.end(), data.begin(), data.end());
    out.insert(out.end(), body.begin(), body.end());
    PutU32(out, ~Crc32(body.data(), body.size()));
}

// The map as an RGBA PNG whose pixel data is one stored (uncompressed) deflate block: the image is 588 bytes, far under a block.
std::vector<uint8_t> Png() {
    std::vector<uint8_t> raw;
    for (int y = 0; y < kSide; ++y) {
        raw.push_back(0);   // filter: none
        for (int x = 0; x < kSide; ++x) {
            const bool on = kMap[y][x] == '#';
            raw.insert(raw.end(), {255, 255, 255, static_cast<uint8_t>(on ? 255 : 0)});
        }
    }
    uint32_t a = 1, b = 0;
    for (const uint8_t byte : raw) {
        a = (a + byte) % 65521u;
        b = (b + a) % 65521u;
    }
    std::vector<uint8_t> z = {0x78, 0x01, 0x01};
    const uint16_t len = static_cast<uint16_t>(raw.size());
    z.insert(z.end(), {static_cast<uint8_t>(len & 0xFF), static_cast<uint8_t>(len >> 8), static_cast<uint8_t>(~len & 0xFF),
                       static_cast<uint8_t>((~len >> 8) & 0xFF)});
    z.insert(z.end(), raw.begin(), raw.end());
    PutU32(z, (b << 16) | a);

    std::vector<uint8_t> out = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    std::vector<uint8_t> ihdr;
    PutU32(ihdr, kSide);
    PutU32(ihdr, kSide);
    ihdr.insert(ihdr.end(), {8, 6, 0, 0, 0});   // 8 bits, RGBA, deflate, no filter, no interlace
    PutChunk(out, "IHDR", ihdr);
    PutChunk(out, "IDAT", z);
    PutChunk(out, "IEND", {});
    return out;
}

ue_wrap::GcPin g_pin;   // the texture is ours and nothing but the images that show it references it
bool g_failed = false;

}  // namespace

void* Texture() {
    if (g_pin.Held() && R::IsLive(g_pin.Raw())) return g_pin.Raw();
    if (g_failed) return nullptr;
    const std::vector<uint8_t> png = Png();
    void* const tex = ue_wrap::umg::CreateTextureFromImageBytes(png.data(), png.size());
    if (!tex || !g_pin.Pin(tex)) {
        g_failed = true;
        UE_LOGW("nameplate_heart: the heart's texture could not be made -- the health item shows its bare number");
        return nullptr;
    }
    // Drawn texel by texel, as the game's pixel icons are; the filter takes effect when the render resource is made again.
    if (!ue_wrap::whiteboard_draw::TextureSetFilterNearest(tex) || !ue_wrap::whiteboard_draw::TextureUpdateResource(tex))
        UE_LOGW("nameplate_heart: the heart's texture kept the engine's smoothing filter");
    return tex;
}

}  // namespace ui::nameplate_heart
