// coop/object_content/kinds/custom_picture.cpp -- the custom picture kind's adapter for the object-content lane (see
// custom_picture.h): what a stream of a host's custom picture is to the lane's sink.
//
// The stream is admitted only for an ask this peer made (custom_picture_want), tagged with the id it asked for. On the bulk
// worker the bytes pass the strict walk, the header's pin (a side of 1 to 1024), the id (their SHA-256 must equal the id asked
// for), and a bounded decode to pixels; on the game thread the pixels become a texture, which the store holds. A client never
// ends the session over a picture: a failure refuses the id for the session and the pieces keep the game's own material
// (MTA logs a checksum mismatch of a downloaded file and goes on, CResourceFileDownloadManager.cpp:313-327).

#include "coop/object_content/kinds/custom_picture.h"
#include "custom_picture_detail.h"

#include "../../net/identity_crypto.h"  // the one SHA-256 the mod uses (co-located with the net library; nothing public wraps it)
#include "coop/net/bulk/bulk_types.h"
#include "coop/net/bulk/picture_encode.h"
#include "coop/net/crc32.h"
#include "coop/net/refusal_tally.h"
#include "coop/object_content/formats/png.h"
#include "coop/object_content/formats/png_decode.h"
#include "ue_wrap/actors/whiteboard.h"
#include "ue_wrap/core/log.h"

#include <algorithm>
#include <cstring>
#include <memory>

namespace coop::object_content::custom_picture {
namespace {

namespace WB = ue_wrap::whiteboard_draw;
namespace PD = formats::png_decode;

// Where the IHDR's width and height sit in a PNG the walk passed: the signature, then the first chunk's length and type.
constexpr size_t kIhdrWidthAt = 16;

coop::net::RefusalTally g_tally{"custom_picture"};   // game thread

// The store is the object a picture lands on: one, always there.
char g_store = 0;

Id IdOf(const Expected& e) {
    Id id{};
    std::copy(e.id, e.id + kIdBytes, id.begin());
    return id;
}

uint32_t Be32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) | (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}

FormatResult Reject(FormatResult r, const char* rule) {
    UE_LOGW("custom_picture: a picture's bytes were refused (%s)", rule);
    return r;
}

FormatResult ResultOf(PD::Refusal why) {
    switch (why) {
    case PD::Refusal::Header: return FormatResult::AllowList;
    case PD::Refusal::Size:   return FormatResult::Dimensions;
    default:                  return FormatResult::Grammar;
    }
}

// ---- the adapter ----

bool Facts(Key, ObjectFacts& out) {
    out = ObjectFacts{};   // no size: a picture's own is the host's
    out.boundBytes = static_cast<uint32_t>(coop::net::bulk::kEncodeMaxBytes);
    return true;
}

void* Resolve(Key) { return &g_store; }

// The worker: the walk, the header's pin, the id, the decode. Pixels leave in the order LowEntry's PixelsToTexture2D reads
// (B, G, R, A), so the game thread only makes the texture.
FormatResult Format(Key key, const uint8_t* bytes, size_t len, const ObjectFacts& facts, const Expected& expected,
                    DecodedPtr& decoded) {
    if (!expected.set || PrefixOf(IdOf(expected)) != key) return Reject(FormatResult::Grammar, "no ask of this peer's names the stream");
    const FormatResult walk = formats::WalkPng(bytes, len, facts);
    if (walk != FormatResult::Ok) return Reject(walk, "the structure walk");
    // The walk passed: the IHDR is the first chunk and its 13 bytes lie inside the bytes.
    const uint32_t w = Be32(bytes + kIhdrWidthAt), h = Be32(bytes + kIhdrWidthAt + 4);
    if (w < 1 || h < 1 || w > PD::kMaxSide || h > PD::kMaxSide) return Reject(FormatResult::Dimensions, "a side outside 1 to 1024");
    uint8_t digest[kIdBytes];
    if (!coop::net::identity_crypto::Sha256(bytes, len, digest)) return Reject(FormatResult::Grammar, "the hash did not run");
    if (std::memcmp(digest, expected.id, kIdBytes) != 0) return Reject(FormatResult::Grammar, "the bytes do not hash to the id asked for");
    PD::Image image;
    const PD::Refusal why = PD::Decode(bytes, len, image);
    if (why != PD::Refusal::None) return Reject(ResultOf(why), PD::RefusalName(why));
    for (size_t i = 0; i + 3 < image.rgba.size(); i += 4) std::swap(image.rgba[i], image.rgba[i + 2]);   // RGBA to BGRA
    auto out = std::make_shared<Decoded>();
    out->width = image.width;
    out->height = image.height;
    out->pixels = std::move(image.rgba);
    decoded = std::move(out);
    return FormatResult::Ok;
}

// The pixels become a texture, the game's own filter and resource as importAssets gives each file it loads, and the store holds it.
ApplyOutcome Land(const Id& id, const Decoded& d) {
    if (store::Has(id)) return ApplyOutcome::Applied;   // held already: the append is idempotent by the full id
    const char* why = nullptr;
    void* const texture = WB::PixelsToTexture(d.pixels.data(), d.width, d.height, &why);
    if (!texture || !WB::TextureSetFilterNearest(texture) || !WB::TextureUpdateResource(texture)) {
        UE_LOGW("custom_picture: a decoded picture did not become a texture (%s) -- refused for the session",
                texture ? "its filter or its resource" : (why ? why : "no texture"));
        store::Refuse(id);
        return ApplyOutcome::DecodeFailed;
    }
    switch (store::Take(id, texture)) {
    case store::Took::Held:
    case store::Took::Present: return ApplyOutcome::Applied;
    case store::Took::Full:
    case store::Took::Failed:  return ApplyOutcome::Refused;
    }
    return ApplyOutcome::Refused;
}

ApplyOutcome Apply(void*, const Landing& in) {
    if (!in.expected || !in.expected->set || !in.decoded || in.decoded->width <= 0 || in.decoded->height <= 0 ||
        in.decoded->pixels.size() != static_cast<size_t>(in.decoded->width) * static_cast<size_t>(in.decoded->height) * 4)
        return ApplyOutcome::Refused;
    const uint32_t generation = in.expected->generation;
    if (!want::Current(generation)) return ApplyOutcome::Refused;   // admitted in a world that has gone since
    const Id id = IdOf(*in.expected);
    const ApplyOutcome outcome = Land(id, *in.decoded);
    want::End(id, generation);
    return outcome;
}

// The stream ended without landing: the id is refused for the session and the ask is over.
void OnStreamFailed(Key, const Expected& expected) {
    if (!want::Current(expected.generation)) return;   // a world change ended it already
    const Id id = IdOf(expected);
    store::Refuse(id);
    want::End(id, expected.generation);
    UE_LOGW("custom_picture: a picture's stream ended before it landed -- its id is refused for the session");
}

}  // namespace

void Install() {
    Adapter a;
    a.kind = kKind;
    a.name = "custom picture";
    a.directions = coop::net::bulk::kHostToClient;
    a.facts = &Facts;
    a.admit = &want::Admit;
    a.format = &Format;
    a.resolve = &Resolve;
    a.apply = &Apply;
    a.hooks.onStreamFailed = &OnStreamFailed;
    Register(a);   // no capture, no claim key: the host sends these pictures from its own encoded bytes
}

void Tick(uint64_t) {
    const auto now = coop::net::RefusalTally::Clock::now();
    for (uint32_t n = want::TakeRefused(); n != 0; --n) g_tally.Note(0, "a picture stream no ask of this peer's answers", now);
    g_tally.Flush(now);
}

void OnWorldChange() {
    want::Clear();
    store::Clear();
}

// ---- the boot selftest: the format pipeline on a picture the host's own encoder made ----

namespace {

using Bytes = coop::net::bulk::Bytes;

void Be32Into(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v >> 24);
    p[1] = static_cast<uint8_t>(v >> 16);
    p[2] = static_cast<uint8_t>(v >> 8);
    p[3] = static_cast<uint8_t>(v);
}

void TestFormat(const std::function<void(bool, const char*)>& check) {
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
    check(made.Ok() && made.png, "the host's encoder makes a picture for the kind's format to read");
    if (!made.Ok() || !made.png) return;
    ObjectFacts facts;
    Facts(0, facts);
    Expected ask;
    ask.set = true;
    std::copy(made.sha256, made.sha256 + kIdBytes, ask.id);
    const Key key = PrefixOf(IdOf(ask));
    const Bytes& png = *made.png;

    ue_wrap::log::Capture held;   // the refusals below say so on purpose
    DecodedPtr decoded;
    check(Format(key, png.data(), png.size(), facts, ask, decoded) == FormatResult::Ok && decoded &&
              decoded->width == kW && decoded->height == kH && decoded->pixels == job.pixels,
          "a picture whose bytes hash to the id asked for decodes to the readback's own B, G, R, A pixels");

    Expected wrong = ask;
    wrong.id[31] ^= 1;
    DecodedPtr none;
    check(Format(PrefixOf(IdOf(wrong)), png.data(), png.size(), facts, wrong, none) == FormatResult::Grammar && !none &&
              held.Holds("hash to the id asked for"),
          "bytes that do not hash to the id asked for are refused, and nothing is decoded");
    check(Format(key + 1, png.data(), png.size(), facts, ask, none) == FormatResult::Grammar && !none,
          "a stream whose key is not its ask's id is refused");
    check(Format(key, png.data(), png.size(), facts, Expected{}, none) == FormatResult::Grammar && !none && held.Holds("no ask"),
          "a stream with no ask is refused");

    Bytes wide = png;
    Be32Into(wide.data() + kIhdrWidthAt, 2000);   // the IHDR's width, over the largest side
    Be32Into(wide.data() + kIhdrWidthAt + 13, coop::net::Crc32(wide.data() + 12, 17));   // its chunk's CRC, so the walk passes it
    check(Format(key, wide.data(), wide.size(), facts, ask, none) == FormatResult::Dimensions && !none && held.Holds("1 to 1024"),
          "a side over 1024 is refused by the header's pin, before the hash is taken");

    Bytes cut(png.begin(), png.end() - 5);
    check(Format(key, cut.data(), cut.size(), facts, ask, none) == FormatResult::Grammar && !none, "a picture cut short is refused");
    check(held.Count(ue_wrap::log::Level::Warn) == 5, "each of the five refusals said its rule once");
}

}  // namespace

void SelfTest(const std::function<void(bool, const char*)>& check) {
    want::SelfTest(check);
    store::SelfTest(check);
    TestFormat(check);
}

}  // namespace coop::object_content::custom_picture
