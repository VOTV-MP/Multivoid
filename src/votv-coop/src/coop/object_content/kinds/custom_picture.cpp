// coop/object_content/kinds/custom_picture.cpp -- the custom picture kind's adapter for the object-content lane (see
// custom_picture.h): what a stream of a host's custom picture is to the lane's sink.
//
// The stream is admitted only for an ask this peer made (custom_picture_want), tagged with the id it asked for. On the bulk
// worker the bytes pass the strict walk, the header's pin (a side of 1 to 1024), the id (their SHA-256 must equal the id asked
// for), and a bounded decode to pixels; on the game thread the pixels become a texture, which the store holds. A client never
// ends the session over a picture, and the pieces keep the game's own material on a failure. A CONTENT fault (the format
// rejected the bytes: not the picture the id names) refuses the id for the session; a TRANSPORT fault (the stream ended with no
// verdict of the format) only ends the ask, and the id stays named for its next paint, until the third such end refuses it. MTA retries a file whose checksum fails on
// another source and gives up only when none is left (CResourceFileDownloadManager.cpp:316-322, :354); the host is the one source
// here, so a hash that fails against it is final, while a stream that merely ended is retried by the next paint.

#include "coop/object_content/kinds/custom_picture.h"
#include "custom_picture_detail.h"

#include "coop/net/bulk/bulk_types.h"
#include "coop/content_policy/host_offer.h"
#include "coop/content_policy/offer.h"
#include "coop/content_policy/policy.h"
#include "coop/net/bulk/picture_encode.h"
#include "coop/net/crc32.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/sha256.h"
#include "coop/object_content/content_detail.h"   // IsHost
#include "coop/object_content/formats/png.h"
#include "coop/object_content/formats/png_decode.h"
#include "ue_wrap/actors/whiteboard.h"
#include "ue_wrap/core/log.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace coop::object_content::custom_picture {
namespace {

namespace WB = ue_wrap::whiteboard_draw;
namespace PD = formats::png_decode;

// Where the IHDR's width and height sit in a PNG the walk passed: the signature, then the first chunk's length and type.
constexpr size_t kIhdrWidthAt = 16;

coop::net::RefusalTally g_tally{"custom_picture"};   // game thread
uint32_t g_owed = 0;                                 // game thread: refusals taken from the want table, not yet told
constexpr uint32_t kNotesPerTick = 64;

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

// The ids whose bytes the format rejected, written by the worker and read by the game thread when the stream's end comes: a
// stream that ended with an id in here failed on its CONTENT, any other end is the transport's. Bounded, oldest dropped. Each id
// carries the rule it broke (a static string), which the drill's watcher is told.
struct Rejection {
    Id          id;
    const char* rule;
};
std::mutex             g_rejectedMu;
std::vector<Rejection> g_rejected;
constexpr size_t kRejectedMax = 16;

void NoteRejected(const Expected& e, const char* rule = "") {
    if (!e.set) return;
    const Id id = IdOf(e);
    std::lock_guard<std::mutex> lk(g_rejectedMu);
    if (std::any_of(g_rejected.begin(), g_rejected.end(), [&id](const Rejection& r) { return r.id == id; })) return;
    if (g_rejected.size() >= kRejectedMax) g_rejected.erase(g_rejected.begin());
    g_rejected.push_back(Rejection{id, rule});
}

// True, and the id forgotten, when the format rejected its bytes; `rule` is the one it broke.
bool TakeRejected(const Id& id, const char*& rule) {
    std::lock_guard<std::mutex> lk(g_rejectedMu);
    const auto it = std::find_if(g_rejected.begin(), g_rejected.end(), [&id](const Rejection& r) { return r.id == id; });
    if (it == g_rejected.end()) return false;
    rule = it->rule;
    g_rejected.erase(it);
    return true;
}

// The transport faults of each id this session (a stream that ended with no verdict of the format): the third refuses the id,
// since a host that keeps ending its streams early would otherwise be asked again at every paint. Game thread.
constexpr uint8_t kTransferFaultsMax = 3;
constexpr size_t kFaultIdsMax = names::kMaxRows;
std::vector<std::pair<Id, uint8_t>> g_faults;   // oldest first

// Counts one transport fault of `id`; true when it was the last one allowed (the entry is forgotten: the id is refused now).
bool CountFault(const Id& id) {
    auto it = std::find_if(g_faults.begin(), g_faults.end(), [&id](const std::pair<Id, uint8_t>& f) { return f.first == id; });
    if (it == g_faults.end()) {
        if (g_faults.size() >= kFaultIdsMax) g_faults.erase(g_faults.begin());
        g_faults.emplace_back(id, uint8_t{0});
        it = std::prev(g_faults.end());
    }
    if (++it->second < kTransferFaultsMax) return false;
    g_faults.erase(it);
    return true;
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
    // From here on the stream is an ask's, and a rejection is a verdict on its content: it is noted for the stream's end.
    const auto reject = [&expected](FormatResult r, const char* rule) {
        NoteRejected(expected, rule);
        return Reject(r, rule);
    };
    const FormatResult walk = formats::WalkPng(bytes, len, facts);
    if (walk != FormatResult::Ok) return reject(walk, "the structure walk");
    // The walk passed: the IHDR is the first chunk and its 13 bytes lie inside the bytes.
    const uint32_t w = Be32(bytes + kIhdrWidthAt), h = Be32(bytes + kIhdrWidthAt + 4);
    if (w < 1 || h < 1 || w > PD::kMaxSide || h > PD::kMaxSide) return reject(FormatResult::Dimensions, "a side outside 1 to 1024");
    uint8_t digest[kIdBytes];
    if (!coop::net::Sha256(bytes, len, digest)) return reject(FormatResult::Grammar, "the hash did not run");
    // picture_red_idcheck_off, the red of the hostile=wrongid arm: the compare is skipped
    if (!red::IdcheckOff() && std::memcmp(digest, expected.id, kIdBytes) != 0) return reject(FormatResult::Grammar, "the bytes do not hash to the id asked for");
    PD::Image image;
    const PD::Refusal why = PD::Decode(bytes, len, image);
    if (why != PD::Refusal::None) return reject(ResultOf(why), PD::RefusalName(why));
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
    if (texture && !WB::TextureSetFilterNearest(texture)) why = "its Filter property did not resolve";
    else if (texture && !WB::TextureUpdateResource(texture)) why = "LowEntry's TextureUpdateResource did not run";
    else if (texture) why = nullptr;
    if (!texture || why) {
        UE_LOGW("custom_picture: a decoded picture did not become a texture (%s) -- refused for the session",
                why ? why : "no texture");
        store::Refuse(id);
        return ApplyOutcome::DecodeFailed;
    }
    switch (store::Take(id, texture)) {
    case store::Took::Held:
        gate::OnLanded(id);   // every piece that names it shows it, a tick later through the gate
        dev::Emit(dev::Event::Held, nullptr);
        return ApplyOutcome::Applied;
    case store::Took::Present: return ApplyOutcome::Applied;
    case store::Took::Full:
        dev::Emit(dev::Event::Failed, "every picture held is shown by a piece: the new one is not held");
        return ApplyOutcome::Refused;
    case store::Took::Failed:
        dev::Emit(dev::Event::Failed, "the picture could not be held (its name or its root)");
        return ApplyOutcome::Refused;
    }
    return ApplyOutcome::Refused;
}

// The ask a stream consumed ends when its apply does, whichever way it leaves (a return, or an exception unwinding): a consumed
// ask never outlives its stream. End is a no-op for a world that has gone since.
struct EndsAsk {
    const Id&      id;
    const uint32_t generation;
    bool           landed = false;   // the transfer line counts it done, else failed
    ~EndsAsk() { want::End(id, generation, landed); }
};

ApplyOutcome Apply(void*, const Landing& in) {
    if (!in.expected || !in.expected->set) return ApplyOutcome::Refused;   // no ask of this peer's: nothing was consumed
    const Id id = IdOf(*in.expected);
    EndsAsk ends{id, in.expected->generation};
    if (!in.decoded || in.decoded->width <= 0 || in.decoded->height <= 0 ||
        in.decoded->pixels.size() != static_cast<size_t>(in.decoded->width) * static_cast<size_t>(in.decoded->height) * 4)
        return ApplyOutcome::Refused;
    if (!want::Current(ends.generation)) return ApplyOutcome::Refused;   // admitted in a world that has gone since
    const ApplyOutcome outcome = Land(id, *in.decoded);
    ends.landed = outcome == ApplyOutcome::Applied;
    return outcome;
}

// The stream ended without landing, and the ask is over. A content fault (the format rejected the bytes) refuses the id for the
// session; a transport fault (the stream ended with no verdict of the format) leaves it named, for the next paint to ask again,
// and the third one of an id refuses it too.
void OnStreamFailed(Key, const Expected& expected) {
    const Id id = IdOf(expected);
    const char* rule = "";
    const bool content = TakeRejected(id, rule);
    if (!want::Current(expected.generation)) return;   // a world change ended it already
    want::End(id, expected.generation, false);
    if (content) {
        store::Refuse(id);
        UE_LOGW("custom_picture: a picture's bytes failed their checks -- its id is refused for the session");
        dev::Emit(dev::Event::Failed, rule);
    } else if (CountFault(id)) {
        store::Refuse(id);
        UE_LOGW("custom_picture: %u transfers failed for one picture -- its id is refused for the session", static_cast<unsigned>(kTransferFaultsMax));
        dev::Emit(dev::Event::Failed, "the third transfer of one picture ended before it landed");
    } else {
        UE_LOGW("custom_picture: a picture's stream ended before it landed -- its id stays named for its next paint");
        dev::Emit(dev::Event::Failed, "a stream ended with no verdict of the format");
    }
}

const char* DenyWhyName(uint8_t why) {
    switch (static_cast<coop::net::PictureDenyWhy>(why)) {
    case coop::net::PictureDenyWhy::NotAnnounced: return "the host denied a Want: it never announced the picture";
    case coop::net::PictureDenyWhy::NoLongerKept: return "the host denied a Want: it no longer keeps the picture";
    case coop::net::PictureDenyWhy::QueueFull:    return "the host denied a Want: its queue for this peer is full";
    case coop::net::PictureDenyWhy::SendFailed:   return "the host denied a Want: it could not send the stream";
    case coop::net::PictureDenyWhy::Repeat:       return "the host denied a Want: a repeat past its bucket";
    }
    return "?";
}

// What this client's picture table offers that it does not hold, for the offer window: each distinct id once, with the bytes
// the host announced. An id refused for the session is not offered, and neither is a row no piece of this client names (the host
// never tells a client that it retired a picture, so a row nothing names may be one the host no longer keeps).
coop::content_policy::offer::Tally OfferedTally() {
    coop::content_policy::offer::Tally t;
    IdSet named, seen;
    Referenced(named);
    for (const names::Row& r : names::Rows()) {
        if (named.count(r.id) == 0 || store::Has(r.id) || store::Refused(r.id) || !seen.insert(r.id).second) continue;
        ++t.count;
        t.bytes += r.bytes;
    }
    return t;
}

// What this client may fetch changed (the row, an answer, a join, a disconnect): the asks go and the generation moves on, so a
// stream admitted before is dropped at its apply, and the queue is asked again when a fetch may go (SHEET F2-CORE E5, E11).
bool g_mayFetch = false;   // seeded as the policy's own gates are: fetch nothing until it says so
bool g_mayShow = false;

// The edge of a gate: true when `last` was open and `now` is shut. The policy notifies on every set, not on every change.
bool ClosedNow(bool& last, bool now) {
    const bool closed = last && !now;
    last = now;
    return closed;
}

void OnPolicyChange(coop::content_policy::Kind kind) {
    if (kind != coop::content_policy::Kind::Pictures) return;
    const bool fetch = coop::content_policy::MayFetch(kind);
    if (fetch != g_mayFetch) {
        g_mayFetch = fetch;
        want::Clear();
    }
    // Pictures stop showing: the held textures leave the lists and are unrooted (a later show asks for them again), and the
    // pieces paint again to the class default below.
    if (ClosedNow(g_mayShow, coop::content_policy::MayShow(kind))) store::DropAll();
    gate::RepaintAll();   // a change of what may show: every piece paints again, 16 a tick, through the gate (E11)
}

}  // namespace

void Install() {
    red::Prime();   // the drill's reds are read here, on the game thread, before the net thread and the worker can ask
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
    coop::content_policy::offer::RegisterProvider(coop::content_policy::Kind::Pictures, &OfferedTally);
    coop::content_policy::host_offer::RegisterHostOffer(coop::content_policy::Kind::Pictures, &host::HasOffer);
    coop::content_policy::OnChange(&OnPolicyChange);
}

void Tick(uint64_t nowMs) {
    gate::Tick();
    if (detail::IsHost()) {
        host::Tick();
        forge::Tick();
        want::ServeTick(nowMs);
    } else {
        want::Pump();
    }
    const auto now = coop::net::RefusalTally::Clock::now();
    // The refusals since the last tick are summed into `g_owed` and told at most kNotesPerTick a tick: a flood of Begins costs
    // the game thread a bounded loop, and the tally's window sums what it is told.
    const uint32_t refused = want::TakeRefused();
    g_owed = refused > UINT32_MAX - g_owed ? UINT32_MAX : g_owed + refused;
    for (uint32_t n = std::min(g_owed, kNotesPerTick); n != 0; --n, --g_owed) {
        static const char* const kNoAsk = "a picture stream no ask of this peer's answers";
        g_tally.Note(0, kNoAsk, now);
        dev::Emit(dev::Event::Tally, kNoAsk);
        dev::Emit(dev::Event::Failed, want::LastRefusalRule());   // armed only: the rule the admit refused it on
    }
    g_tally.Flush(now);
}

void NoteRefusal(uint8_t slot, const char* why) {
    g_tally.Note(slot, why, coop::net::RefusalTally::Clock::now());
    dev::Emit(dev::Event::Tally, why);
}

void OnWorldChange() {
    g_faults.clear();
    want::Clear();
    want::ClearQueued();
    want::ClearServed();
    store::Clear();
    names::Clear();
    host::Clear();
    forge::Clear();
    gate::OnWorldChange();
}

void OnPictureWant(int slot, const coop::net::PictureWantPayload& p) {
    Id id{};
    std::copy(p.id, p.id + kIdBytes, id.begin());
    want::OnWant(slot, id);
}

void NoteWireRefusal(int senderSlot, const char* why) {
    NoteRefusal(static_cast<uint8_t>(senderSlot >= 0 && senderSlot <= UINT8_MAX ? senderSlot : 0), why);
}

void OnPictureDeny(const coop::net::PictureDenyPayload& p) {
    Id id{};
    std::copy(p.id, p.id + kIdBytes, id.begin());
    if (!want::Denied(id)) {
        NoteRefusal(0, "a denial of a Want this client has no unstarted ask for");
        return;
    }
    NoteRefusal(0, DenyWhyName(p.why));   // the ask is over and the id stays named; said once a window, by reason
}

void OnPeerLeft(int slot) { want::OnPeerLeft(slot); }

void OnPeerWorldReady(int slot) { host::OnPeerWorldReady(slot); }

// ---- the boot selftest: the format pipeline on a picture the host's own encoder made ----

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
    // Bytes that pass the walk and hash to the id asked for, and still do not decode: the decode's own reason is told, and the
    // kind's result is the grammar's.
    const Bytes broken = WithBrokenAdler(png);
    Expected brokenAsk;
    brokenAsk.set = true;
    check(coop::net::Sha256(broken.data(), broken.size(), brokenAsk.id), "the hash of the picture with a broken Adler-32 is taken");
    check(Format(PrefixOf(IdOf(brokenAsk)), broken.data(), broken.size(), facts, brokenAsk, none) == FormatResult::Grammar && !none &&
              held.Holds("Adler-32"),
          "bytes that pass the walk and the hash but do not decode are refused with the decode's reason, and nothing is landed");

    // What each reason the decode gives becomes at the kind's format.
    check(ResultOf(PD::Refusal::Header) == FormatResult::AllowList, "a header outside the layout is an allow-list refusal");
    check(ResultOf(PD::Refusal::Size) == FormatResult::Dimensions, "a side outside 1 to 1024 is a dimensions refusal");
    bool restAreGrammar = true;
    for (const PD::Refusal r : {PD::Refusal::Signature, PD::Refusal::Grammar, PD::Refusal::Zlib, PD::Refusal::Adler, PD::Refusal::Bomb,
                                PD::Refusal::Short, PD::Refusal::Trailing, PD::Refusal::Filter, PD::Refusal::Memory})
        restAreGrammar = restAreGrammar && ResultOf(r) == FormatResult::Grammar;
    check(restAreGrammar, "every other reason the decode gives is a grammar refusal");

    check(held.Count(ue_wrap::log::Level::Warn) == 6, "each of the six refusals said its rule once");
}

// How an ask's stream ending is told: a transport fault leaves the id named, a content fault refuses it.
void TestStreamEnd(const std::function<void(bool, const char*)>& check) {
    want::Clear();
    store::Clear();
    {
        std::lock_guard<std::mutex> lk(g_rejectedMu);
        g_rejected.clear();   // TestFormat's rejections are not an ask's
    }
    ue_wrap::log::Capture held;   // the failures below say so on purpose
    Id a{};
    a[0] = 0x31;
    a[7] = 0x22;
    Expected e;
    check(want::Add(a, 100) == want::Added::New && want::Admit(PrefixOf(a), 100, e), "a stream is admitted for an ask");
    OnStreamFailed(PrefixOf(a), e);
    check(want::Count() == 0 && !store::Refused(a) && want::CountsNow().failed == 1,
          "a stream that ended with no verdict of the format ends the ask failed and leaves the id named");
    check(want::Add(a, 100) == want::Added::New && want::Admit(PrefixOf(a), 100, e), "the id may be asked for again after a transport fault");
    NoteRejected(e);
    OnStreamFailed(PrefixOf(a), e);
    check(want::Count() == 0 && store::Refused(a) && want::Add(a, 100) == want::Added::Refused,
          "a stream whose bytes the format rejected refuses the id for the session");
    {
        std::lock_guard<std::mutex> lk(g_rejectedMu);
        g_rejected.clear();
    }
    // A host that keeps ending the stream early is asked three times, not for ever.
    g_faults.clear();
    Id c{};
    c[0] = 0x32;
    c[7] = 0x23;
    for (int i = 0; i < kTransferFaultsMax; ++i) {
        check(!store::Refused(c) && want::Add(c, 100) == want::Added::New && want::Admit(PrefixOf(c), 100, e),
              "an id with fewer than three transport faults is asked for again");
        OnStreamFailed(PrefixOf(c), e);
    }
    check(store::Refused(c) && want::Add(c, 100) == want::Added::Refused && held.Holds("3 transfers failed"),
          "the third transport fault of an id refuses it for the session, and says so");
    g_faults.clear();
    store::Clear();
    want::Clear();
}

// A denial from the host ends the ask, said once a window; one for an id with no ask changes nothing and is tallied.
void TestDeny(const std::function<void(bool, const char*)>& check) {
    want::Clear();
    ue_wrap::log::Capture held;   // the tally's first line says so on purpose
    g_tally.Clear();
    Id d{};
    d[0] = 0x41;
    d[7] = 0x24;
    check(want::Add(d, 100) == want::Added::New && want::Count() == 1, "an ask is held for the denial");
    coop::net::PictureDenyPayload deny{};
    std::copy(d.begin(), d.end(), deny.id);
    deny.why = static_cast<uint8_t>(coop::net::PictureDenyWhy::NotAnnounced);
    OnPictureDeny(deny);
    check(want::Count() == 0 && held.Count(ue_wrap::log::Level::Warn) == 1 && held.Holds("it never announced"),
          "a denial from the host ends the ask and is said once, with its reason");
    OnPictureDeny(deny);
    check(want::Count() == 0 && held.Count(ue_wrap::log::Level::Warn) == 1, "a denial for an id with no ask changes nothing, and the burst's line is not said again");
    g_tally.Clear();
    NoteWireRefusal(2, "a picture denial the wrong way or of the wrong length");
    check(held.Holds("the wrong way or of the wrong length"), "a denial from a client or of the wrong length is dropped and tallied, its sender named");
    g_tally.Clear();
    want::Clear();
}

}  // namespace

void SelfTest(const std::function<void(bool, const char*)>& check) {
    names::SelfTest(check);
    SelfTestFamily(check);
    want::SelfTest(check);
    store::SelfTest(check);
    host::SelfTest(check);
    uses::SelfTest(check);
    gate::SelfTest(check);
    bool shown = false;
    check(!ClosedNow(shown, true) && ClosedNow(shown, false), "show then hide is one closing edge");
    check(!ClosedNow(shown, false) && !ClosedNow(shown, false), "hide then hide does nothing");
    {
        // The refusals the selftests above made are summed in an open window, and closing it says so on purpose: the line is held,
        // not logged, and asserted as said. (They are not the session's.)
        ue_wrap::log::Capture held;
        g_tally.Clear();
        check(held.Count(ue_wrap::log::Level::Warn) == 1 && held.Holds("before the session ended") &&
                  held.Holds("a Want past the peer's queue"),
              "the selftests' refusals are summed into one line when the window is closed");
    }
    TestFormat(check);
    TestStreamEnd(check);
    TestDeny(check);
}

}  // namespace coop::object_content::custom_picture
