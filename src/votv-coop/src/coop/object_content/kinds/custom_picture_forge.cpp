// coop/object_content/kinds/custom_picture_forge.cpp -- the [dev] picture_forge knob (the HOST of the picture drill's hostile arm, see
// coop/dev/picture_drill_hostile.cpp): a host that forges exactly ONE thing of what it announces or answers, so the client's refusals
// can be seen to hold. Off by default; it does nothing on a client. Every forged PNG is made here from the bytes the host's encoder
// made of its own fixture (nothing on disk); the real announce path is untouched, the forge sits in the row's send and in the
// answer's bytes (host::BytesOf).
//   begin    the row is not sent: its picture is streamed to the clients, which never asked for it
//   wrongid  the bytes answering the row's id are another valid picture's
//   ihdr     the row names a PNG whose IHDR says 2048 x 2048
//   bomb     the row names a PNG whose IDAT inflates past what its IHDR announces
//   filter   the row names a PNG with a filter byte of 5 on one row
//   rows     with the first row, kForgedRows more rows nothing names
//   ids      with the first row, kForgedIds rows with a picture each, for pieces the drill places under those names

#include "custom_picture_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/bulk/bulk_send.h"
#include "coop/net/bulk/file_type.h"
#include "coop/net/crc32.h"
#include "coop/net/session.h"
#include "coop/net/sha256.h"
#include "coop/object_content/content_detail.h"
#include "coop/object_content/formats/png_decode.h"
#include "coop/object_content/kinds/custom_picture_dev.h"
#include "coop/player/slot_count.h"

#include "miniz.h"

#include <algorithm>
#include <cstring>
#include <deque>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>

namespace coop::object_content::custom_picture::forge {
namespace {

namespace D = coop::object_content::detail;
namespace PD = formats::png_decode;
using coop::net::bulk::Bytes;

constexpr size_t kHeldBytesMax = 128;      // the forged answers kept: a bound on a dev knob
constexpr size_t kRowsPerTick = 16;        // forged rows sent each tick, so the reliable queue is never flooded
constexpr size_t kBombBytes = 32u << 20;   // what the bomb's IDAT inflates to
constexpr size_t kIhdrAt = 16;             // where the first chunk's data (width, height) sits in a PNG
constexpr size_t kIhdrCrcAt = 29;

std::unordered_map<Id, BytesPtr, IdHash>        g_bytes;   // forged bytes, by the id a Want names
std::unordered_map<Id, names::Row, IdHash>      g_done;    // a real id's row as it was sent (forged once, the same ever after)
std::deque<names::Row>                          g_pending; // forged rows not yet sent

void PutBe32(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v >> 24);
    p[1] = static_cast<uint8_t>(v >> 16);
    p[2] = static_cast<uint8_t>(v >> 8);
    p[3] = static_cast<uint8_t>(v);
}

uint32_t Be32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) | (static_cast<uint32_t>(p[2]) << 8) | p[3];
}

void AddChunk(Bytes& out, const char (&type)[5], const uint8_t* data, size_t len) {
    uint8_t be[4];
    PutBe32(be, static_cast<uint32_t>(len));
    out.insert(out.end(), be, be + 4);
    const size_t at = out.size();
    out.insert(out.end(), type, type + 4);
    if (len) out.insert(out.end(), data, data + len);
    PutBe32(be, coop::net::Crc32(out.data() + at, 4 + len));
    out.insert(out.end(), be, be + 4);
}

// A PNG of `w` x `h` whose one IDAT is the zlib stream of `raw` (the filtered scanlines): the layout the client's walk allows.
BytesPtr MakePng(uint32_t w, uint32_t h, const Bytes& raw) {
    size_t zlen = 0;
    void* const z = tdefl_compress_mem_to_heap(raw.data(), raw.size(), &zlen, TDEFL_WRITE_ZLIB_HEADER | 32);
    if (!z) return nullptr;
    static const uint8_t kSignature[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    auto png = std::make_shared<Bytes>(kSignature, kSignature + 8);
    uint8_t ihdr[13] = {};
    PutBe32(ihdr, w);
    PutBe32(ihdr + 4, h);
    ihdr[8] = 8;    // 8-bit
    ihdr[9] = 6;    // RGBA
    AddChunk(*png, "IHDR", ihdr, sizeof(ihdr));
    AddChunk(*png, "IDAT", static_cast<const uint8_t*>(z), zlen);
    AddChunk(*png, "IEND", nullptr, 0);
    mz_free(z);
    return png;
}

// The scanlines of `img` with filter byte 0, except row `badRow` (-1: none), which carries `bad`.
Bytes Raw(const PD::Image& img, int badRow, uint8_t bad) {
    const size_t stride = static_cast<size_t>(img.width) * 4;
    Bytes raw;
    raw.reserve(static_cast<size_t>(img.height) * (1 + stride));
    for (int y = 0; y < img.height; ++y) {
        raw.push_back(y == badRow ? bad : uint8_t{0});
        const uint8_t* const row = img.rgba.data() + static_cast<size_t>(y) * stride;
        raw.insert(raw.end(), row, row + stride);
    }
    return raw;
}

void Hold(const Id& id, BytesPtr bytes) {
    if (!bytes || g_bytes.size() >= kHeldBytesMax) return;
    g_bytes[id] = std::move(bytes);
}

// `row` with the id and size of `bytes`, which are held to answer a Want for that id.
void Forged(const names::Row& row, BytesPtr bytes, names::Row& out) {
    if (!bytes) return;
    out = row;
    if (!coop::net::Sha256(bytes->data(), bytes->size(), out.id.data())) return;
    out.bytes = static_cast<uint32_t>(bytes->size());
    Hold(out.id, std::move(bytes));
}

// The row to every client (a forged one: the host's own SendRow is not used, it would forge it again).
void SendPayload(const names::Row& r) {
    coop::net::Session* const s = D::Sess();
    if (!s || !s->connected()) return;
    coop::net::PictureIdPayload p{};
    p.list = static_cast<uint8_t>(r.list);
    for (size_t i = 0; i < r.name.size() && i < coop::net::kPictureNameMax; ++i) p.name[i] = static_cast<uint16_t>(r.name[i]);
    std::copy(r.id.begin(), r.id.end(), p.id);
    p.bytes = r.bytes;
    s->SendReliable(coop::net::ReliableKind::PictureId, &p, sizeof(p));
}

// The picture streamed with no ask, as type File: to `slot`, or to every client that is ready.
void StreamUnasked(const names::Row& row, const BytesPtr& bytes, int slot) {
    coop::net::Session* const s = D::Sess();
    if (!s) return;
    coop::net::bulk::FileMeta meta;
    meta.kind = kFileKind;
    std::memcpy(meta.id, row.id.data(), row.id.size());
    uint8_t wire[coop::net::bulk::kMetaBytes];
    coop::net::bulk::EncodeFileMeta(meta, wire);
    for (int to = 1; to < coop::players::kMaxPeers; ++to) {
        if (slot >= 1 ? to != slot : !s->IsSlotReady(to)) continue;
        coop::net::bulk::Send(to, coop::net::bulk::kTypeFile, wire, bytes);
    }
}

void QueueRows(const PD::Image& base, bool pictures) {
    const size_t count = pictures ? dev::kForgedIds : dev::kForgedRows;
    for (size_t k = 0; k < count; ++k) {
        names::Row r;
        r.name = dev::ForgedName(k);
        if (pictures) {
            r.list = names::List::PicsH;
            PD::Image v = base;
            for (size_t b = 0; b < 4; ++b) v.rgba[b] = static_cast<uint8_t>(k * (b + 3) + 17);   // a pixel of its own per picture
            const BytesPtr png = MakePng(static_cast<uint32_t>(v.width), static_cast<uint32_t>(v.height), Raw(v, -1, 0));
            Forged(r, png, r);
            if (r.bytes == 0) continue;
        } else {
            r.list = names::List::Posters;
            r.id[0] = static_cast<uint8_t>(k);
            r.id[1] = static_cast<uint8_t>(k >> 8);
            r.id[2] = 0xA5;
            r.id[7] = 0x5A;
            r.bytes = 1000;
        }
        g_pending.push_back(std::move(r));
    }
}

}  // namespace

Mode ModeNow() {
    static const Mode mode = [] {
        const std::string v = coop::config::ResolveEnum(coop::config_registry::rows::picture_forge);
        return v == "begin"     ? Mode::Begin
               : v == "wrongid" ? Mode::Wrongid
               : v == "ihdr"    ? Mode::Ihdr
               : v == "bomb"    ? Mode::Bomb
               : v == "filter"  ? Mode::Filter
               : v == "rows"    ? Mode::Rows
               : v == "ids"     ? Mode::Ids
                                : Mode::Off;
    }();
    return mode;
}

bool Row(const names::Row& row, int slot, names::Row& out) {
    out = row;
    const Mode mode = ModeNow();
    if (mode == Mode::Off || !D::IsHost()) return true;
    const auto seen = g_done.find(row.id);
    if (seen != g_done.end()) {   // a repeat of a row (a joiner's replay): as it was sent the first time
        out = seen->second;
        return mode != Mode::Begin;
    }
    const BytesPtr real = host::BytesOf(row.id);
    PD::Image img;
    const bool decoded = real && PD::Decode(real->data(), real->size(), img) == PD::Refusal::None;
    g_done[row.id] = row;
    switch (mode) {
    case Mode::Begin:
        if (real) StreamUnasked(row, real, slot);
        return false;
    case Mode::Wrongid:
        if (decoded) {
            img.rgba[0] ^= 0x55;   // another valid picture, held under the real id
            const BytesPtr forged = MakePng(static_cast<uint32_t>(img.width), static_cast<uint32_t>(img.height), Raw(img, -1, 0));
            Hold(row.id, forged);
            // The row announces the size of the bytes that answer it, so the stream passes the length check at admit and meets the
            // hash check, which is what this forge tests (the re-encoded PNG is not the size the real one was).
            if (forged) out.bytes = static_cast<uint32_t>(forged->size());
        }
        break;
    case Mode::Ihdr:
        if (real && real->size() > kIhdrCrcAt + 4) {
            auto b = std::make_shared<Bytes>(*real);
            PutBe32(b->data() + kIhdrAt, 2048);
            PutBe32(b->data() + kIhdrAt + 4, 2048);
            PutBe32(b->data() + kIhdrCrcAt, coop::net::Crc32(b->data() + 12, 17));   // the IHDR chunk's CRC, so the walk passes it
            Forged(row, b, out);
        }
        break;
    case Mode::Bomb:
        if (real && real->size() > kIhdrCrcAt + 4)   // the real IHDR, and an IDAT that inflates to far more than it announces
            Forged(row, MakePng(Be32(real->data() + kIhdrAt), Be32(real->data() + kIhdrAt + 4), Bytes(kBombBytes, 0)), out);
        break;
    case Mode::Filter:
        if (decoded) Forged(row, MakePng(static_cast<uint32_t>(img.width), static_cast<uint32_t>(img.height), Raw(img, std::min(3, img.height - 1), 5)), out);
        break;
    case Mode::Rows:
    case Mode::Ids:
        if (decoded) QueueRows(img, mode == Mode::Ids);
        break;
    case Mode::Off: break;
    }
    g_done[row.id] = out;
    return true;
}

BytesPtr BytesOf(const Id& id) {
    if (g_bytes.empty()) return nullptr;
    const auto it = g_bytes.find(id);
    return it == g_bytes.end() ? nullptr : it->second;
}

void Tick() {
    for (size_t n = 0; n < kRowsPerTick && !g_pending.empty(); ++n) {
        SendPayload(g_pending.front());
        g_pending.pop_front();
    }
}

void Clear() {
    g_bytes.clear();
    g_done.clear();
    g_pending.clear();
}

}  // namespace coop::object_content::custom_picture::forge
