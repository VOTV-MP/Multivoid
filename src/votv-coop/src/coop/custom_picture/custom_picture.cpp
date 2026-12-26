// coop/custom_picture/custom_picture.cpp -- the custom picture kind (see custom_picture.h): what a file of this kind is
// to coop/content_fetch, which asks the host for it by its hash. On the bulk worker the bytes, their SHA-256 compared already,
// pass the strict walk, the header's pin (a side of 1 to 1024) and a bounded decode to pixels; on the game thread the pixels
// become a texture, which the store holds. A client never ends the session over a picture, and the pieces keep the game's own
// material on a failure. MTA retries a file whose checksum fails on another source and gives up only when none is left
// (CResourceFileDownloadManager.cpp:316-322, :354); the host is the one source here, so bytes it sends that fail their checks
// are final, while a transfer that merely ended is retried.

#include "coop/custom_picture/custom_picture.h"
#include "custom_picture_detail.h"

#include "coop/content_fetch/content_fetch.h"
#include "coop/content_policy/content_lanes.h"
#include "coop/content_policy/host_list.h"
#include "coop/content_policy/host_offer.h"
#include "coop/content_policy/policy.h"
#include "coop/net/crc32.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/sha256.h"
#include "coop/object_content/content_detail.h"   // IsHost
#include "coop/player/slot_count.h"               // kMaxPeers
#include "coop/object_content/formats/png.h"
#include "coop/object_content/formats/png_decode.h"
#include "ue_wrap/actors/whiteboard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/world_identity.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace coop::custom_picture {
namespace {

namespace CF = coop::content_fetch;
namespace WB = ue_wrap::whiteboard_draw;
namespace PD = coop::object_content::formats::png_decode;
namespace OC = coop::object_content;

// Where the IHDR's width and height sit in a PNG the walk passed: the signature, then the first chunk's length and type.
constexpr size_t kIhdrWidthAt = 16;

coop::net::RefusalTally g_tally{"custom_picture"};   // game thread
bool g_worldListening = false;                        // game thread: the listener is taken on the first ticks, not at boot

uint32_t Be32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) | (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}

// ---- what the kind registers ----

// A decoded picture: width * height * 4 bytes, rows top to bottom, B, G, R, A.
struct Pixels {
    int32_t              width = 0;
    int32_t              height = 0;
    std::vector<uint8_t> pixels;
};

// A worker, or the store's thread for a kept file: the walk, the header's pin, the decode. Pixels leave in the order LowEntry's PixelsToTexture2D reads, so the
// game thread only makes the texture.
CF::Checked Check(const Id&, const uint8_t* bytes, size_t len) {
    OC::ObjectFacts facts;   // no size: a picture's own is the host's
    facts.boundBytes = static_cast<uint32_t>(kMaxPictureBytes);
    if (OC::formats::WalkPng(bytes, len, facts) != OC::FormatResult::Ok) return {nullptr, "the structure walk"};
    // The walk passed: the IHDR is the first chunk and its 13 bytes lie inside the bytes.
    const uint32_t w = Be32(bytes + kIhdrWidthAt), h = Be32(bytes + kIhdrWidthAt + 4);
    if (w < 1 || h < 1 || w > PD::kMaxSide || h > PD::kMaxSide) return {nullptr, "a side outside 1 to 1024"};
    PD::Image image;
    const PD::Refusal why = PD::Decode(bytes, len, image);
    if (why != PD::Refusal::None) return {nullptr, PD::RefusalName(why)};
    for (size_t i = 0; i + 3 < image.rgba.size(); i += 4) std::swap(image.rgba[i], image.rgba[i + 2]);   // RGBA to BGRA
    auto out = std::make_shared<Pixels>();
    out->width = image.width;
    out->height = image.height;
    out->pixels = std::move(image.rgba);
    return {std::move(out), nullptr};
}

// The pixels become a texture, the game's own filter and resource as importAssets gives each file it loads, and the store holds it.
CF::Landed Land(const Id& id, void* product) {
    if (store::Has(id)) return CF::Landed::Kept;   // held already: the append is idempotent by the full id
    const Pixels& d = *static_cast<const Pixels*>(product);
    const char* why = nullptr;
    void* const texture = WB::PixelsToTexture(d.pixels.data(), d.width, d.height, &why);
    if (texture && !WB::TextureSetFilterNearest(texture)) why = "its Filter property did not resolve";
    else if (texture && !WB::TextureUpdateResource(texture)) why = "LowEntry's TextureUpdateResource did not run";
    else if (texture) why = nullptr;
    if (!texture || why) {
        UE_LOGW("custom_picture: a decoded picture did not become a texture (%s)", why ? why : "no texture");
        return CF::Landed::Refuse;
    }
    switch (store::Take(id, texture)) {
    case store::Took::Held:
        gate::OnLanded(id);   // every piece that names it shows it, a tick later through the gate
        dev::Emit(dev::Event::Held, nullptr);
        return CF::Landed::Kept;
    case store::Took::Present: return CF::Landed::Kept;
    case store::Took::Full:
        dev::Emit(dev::Event::Failed, "every picture held is shown by a piece: the new one is not held");
        return CF::Landed::NoRoom;
    case store::Took::Failed: return CF::Landed::Refuse;
    }
    return CF::Landed::Refuse;
}

// How an ask ended without landing, or a stream nobody asked for: the kind's tally, and the drill's two events.
void Told(CF::Told what, const Id&, const char* rule) {
    switch (what) {
    case CF::Told::Unasked:   // the module's own tally says the line
        dev::Emit(dev::Event::Tally, "a picture stream no ask of this peer's answers");
        break;
    case CF::Told::Denied: NoteRefusal(0, rule); return;   // the ask is over and nothing failed
    case CF::Told::Retried: NoteRefusal(0, rule); break;
    case CF::Told::Refused: UE_LOGW("custom_picture: a picture is refused for this connection (%s)", rule); break;
    }
    dev::Emit(dev::Event::Failed, rule);
}

// The host gives out what its announce cache holds.
uint32_t SizeOfPicture(const Id& id) {
    const coop::net::bulk::BytesPtr bytes = host::BytesOf(id);
    return bytes ? static_cast<uint32_t>(bytes->size()) : 0;
}

// ---- the content policy ----

bool g_mayShow = false;   // seeded as the policy's own gates are: show nothing until it says so

// The edge of a gate: true when `last` was open and `now` is shut. The policy notifies on every set, not on every change.
bool ClosedNow(bool& last, bool now) {
    const bool closed = last && !now;
    last = now;
    return closed;
}

void OnPolicyChange(coop::content_policy::Kind kind) {
    if (kind != coop::content_policy::Kind::Pictures) return;
    // Pictures stop showing: the held textures leave the lists and are unrooted (a later show asks for them again), each letting
    // one that found no room try again, and the pieces paint again to the class default below.
    if (ClosedNow(g_mayShow, coop::content_policy::MayShow(kind))) {
        const size_t gone = store::HeldCount();
        store::DropAll();
        for (size_t n = 0; n < gone; ++n) CF::RoomCame(kFileKind);
    }
    gate::RepaintAll();   // a change of what may show: every piece paints again, 16 a tick, through the gate (E11)
}

void OnWorldReplaced() noexcept { OnWorldChange(); }

// ---- the kind's lane (coop/content_policy/content_lanes) ----

// Each tick: the gate's repaints, the host's picture work and the tally.
void LaneTick(coop::net::Session&) {
    if (!g_worldListening) g_worldListening = ue_wrap::world_identity::AddWorldChangeListener(&OnWorldReplaced);
    gate::Tick();
    if (OC::detail::IsHost()) {
        host::Tick();
        forge::Tick();
    }
    g_tally.Flush(coop::net::RefusalTally::Clock::now());
}

// Host: the slot's world is ready: it is sent the picture table, a PictureId row for each picture announced.
void LaneJoin(int slot) {
    if (slot >= 1 && slot < coop::players::kMaxPeers) host::OnPeerWorldReady(slot);
}

// PictureId, the host's to its clients, exact length. The row's own rules are the table's.
void LaneRow(coop::net::ReliableKind, int senderSlot, bool isClient, const void* payload, size_t len) {
    coop::net::PictureIdPayload p{};
    if (!isClient || len != sizeof(p)) {
        NoteRefusal(static_cast<uint8_t>(senderSlot >= 0 && senderSlot <= UINT8_MAX ? senderSlot : 0),
                    "a picture table row the wrong way or of the wrong length");
        return;
    }
    std::memcpy(&p, payload, sizeof(p));
    OnPictureId(p);
}

}  // namespace

void Install() {
    red::Prime();   // the drill's reds are read here, on the game thread
    CF::KindRow row;
    row.number = kFileKind;
    row.largest = static_cast<uint32_t>(kMaxPictureBytes);
    row.check = &Check;
    row.land = &Land;
    row.told = &Told;
    row.sizeOf = &SizeOfPicture;
    row.bytesOf = &host::BytesOf;
    row.holds = &store::Has;
    CF::Register(row);
    coop::content_policy::host_offer::RegisterHostOffer(coop::content_policy::Kind::Pictures, &host::HasOffer);
    coop::content_policy::host_list::Register(coop::content_policy::Kind::Pictures, &host::AllAnnounced);
    coop::content_policy::OnChange(&OnPolicyChange);
    coop::content_policy::content_lanes::Lane lane;
    lane.tick = &LaneTick;
    lane.sendJoin = &LaneJoin;
    lane.rowKind = coop::net::ReliableKind::PictureId;
    lane.onRow = &LaneRow;
    coop::content_policy::content_lanes::Register(coop::content_policy::Kind::Pictures, lane);
}

void NoteRefusal(uint8_t slot, const char* why) {
    g_tally.Note(slot, why, coop::net::RefusalTally::Clock::now());
    dev::Emit(dev::Event::Tally, why);
}

void OnWorldChange() {
    store::Clear();
    names::Clear();
    host::Clear();
    forge::Clear();
    gate::OnWorldChange();
}

// ---- the boot selftest: the check on a picture the host's own encoder made ----

namespace {

using Bytes = coop::net::bulk::Bytes;

void Be32Into(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v >> 24);
    p[1] = static_cast<uint8_t>(v >> 16);
    p[2] = static_cast<uint8_t>(v >> 8);
    p[3] = static_cast<uint8_t>(v);
}

// `png` with the last byte of its last IDAT (the Adler-32's) changed and that chunk's CRC made again: it still passes the walk.
Bytes WithBrokenAdler(const Bytes& png) {
    Bytes out = png;
    size_t pos = 8, lastData = 0, lastLen = 0;   // past the 8-byte signature
    while (out.size() - pos >= 12) {
        const uint32_t len = Be32(out.data() + pos);
        if (len > out.size() - pos - 12) break;
        if (std::memcmp(out.data() + pos + 4, "IDAT", 4) == 0) {
            lastData = pos + 8;
            lastLen = len;
        }
        pos += 12 + static_cast<size_t>(len);
    }
    if (lastLen == 0) return out;
    out[lastData + lastLen - 1] ^= 1;
    Be32Into(out.data() + lastData + lastLen, coop::net::Crc32(out.data() + lastData - 4, 4 + lastLen));
    return out;
}

void TestCheck(const std::function<void(bool, const char*)>& check) {
    constexpr int32_t kW = 24, kH = 16;
    coop::net::bulk::EncodeJob job;
    job.width = kW;
    job.height = kH;
    job.pixels.resize(static_cast<size_t>(kW) * kH * 4);
    uint32_t s = 99;
    for (uint8_t& b : job.pixels) {
        s = s * 1664525u + 1013904223u;
        b = static_cast<uint8_t>(s >> 24);
    }
    const coop::net::bulk::EncodeResult made = coop::net::bulk::ProcessEncode(job);
    check(made.Ok() && made.png, "the host's encoder makes a picture for the kind's check to read");
    if (!made.Ok() || !made.png) return;
    const Bytes& png = *made.png;
    const Id id{};   // the module has compared the hash before the check runs
    const auto refusedOn = [&id](const Bytes& b, const char* rule) {
        const CF::Checked got = Check(id, b.data(), b.size());
        return !got.product && got.refusal && std::strstr(got.refusal, rule) != nullptr;
    };

    const CF::Checked good = Check(id, png.data(), png.size());
    const Pixels* const px = static_cast<const Pixels*>(good.product.get());
    check(!good.refusal && px && px->width == kW && px->height == kH && px->pixels == job.pixels,
          "a picture decodes to the readback's own B, G, R, A pixels");

    Bytes wide = png;
    Be32Into(wide.data() + kIhdrWidthAt, 2000);   // the IHDR's width, over the largest side
    Be32Into(wide.data() + kIhdrWidthAt + 13, coop::net::Crc32(wide.data() + 12, 17));   // its chunk's CRC, so the walk passes it
    check(refusedOn(wide, "1 to 1024"), "a side over 1024 is refused by the header's pin");

    check(refusedOn(Bytes(png.begin(), png.end() - 5), "the structure walk"), "a picture cut short is refused");
    // Bytes that pass the walk and still do not decode: the decode's own reason is the refusal.
    check(refusedOn(WithBrokenAdler(png), "Adler-32"),
          "bytes that pass the walk but do not decode are refused with the decode's reason");
}

}  // namespace

bool RunSelftest() {
    static std::once_flag ran;
    static bool verdict = false;
    std::call_once(ran, [] {
        int pass = 0, total = 0;
        const std::function<void(bool, const char*)> check = [&pass, &total](bool ok, const char* what) {
            ++total;
            if (ok) ++pass;
            else ue_wrap::log::WriteUncaptured(ue_wrap::log::Level::Error, "custom_picture selftest FAIL: %s", what);
        };
        names::SelfTest(check);
        SelfTestFamily(check);
        store::SelfTest(check);
        host::SelfTest(check);
        uses::SelfTest(check);
        gate::SelfTest(check);
        bool shown = false;
        check(!ClosedNow(shown, true) && ClosedNow(shown, false), "show then hide is one closing edge");
        check(!ClosedNow(shown, false) && !ClosedNow(shown, false), "hide then hide does nothing");
        TestCheck(check);
        verdict = pass == total;
        if (verdict) UE_LOGI("custom_picture selftest: ALL PASS (%d checks)", total);
        else UE_LOGE("custom_picture selftest FAIL: %d of %d checks passed", pass, total);
    });
    return verdict;
}

}  // namespace coop::custom_picture
