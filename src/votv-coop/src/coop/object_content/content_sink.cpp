// coop/object_content/content_sink.cpp -- the Picture type's sink (see content_detail.h): the judge of every stream of an
// object's picture, on every role, and the strikes a hostile one earns.
//
// AdmitBegin (the net thread) holds a stream to its kind, its direction, its object's bound, its canonical meta and the
// sender's two buckets; Validate (the worker) has the kind walk the bytes before anything decodes them; Apply (the game
// thread) judges the object, then the kind draws it. On the host a client's picture is applied to the host's OWN object and
// the host's re-capture is what goes on to the others: the client's bytes are never relayed.
//
// STRIKES (found on any thread, counted on the game thread, three end the client with MV-H39): a grammar or allow-list
// violation, a size that is not the object's, a meta that is not canonical, an unknown kind, and the fifth and every later
// decode failure of a walk that passed. FREE (tallied only): everything an honest player can cause. The counts are kept per
// person for the host session (its proved guid), so a reconnect does not start them again.

#include "coop/object_content/content_detail.h"

#include "coop/object_content/content_dev.h"
#include "coop/net/bulk/picture_type.h"
#include "coop/net/end_reason.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/net_clock.h"
#include "coop/player/slot_count.h"  // kMaxPeers
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/player/roster_ledger.h"  // PerSlotState: the counts of a peer with no proved identity are of its occupant's life
#include "ue_wrap/core/log.h"

#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

namespace coop::object_content {
namespace detail {

void Refused(int slot, const char* why);

namespace sink {
namespace {

enum class Strike : uint8_t { MalformedMeta, UnknownKind, Direction, Grammar, AllowList, Dimensions, DecodeFailures };

const char* StrikeName(Strike s) {
    switch (s) {
    case Strike::MalformedMeta:   return "a meta that is not canonical";
    case Strike::UnknownKind:     return "a kind nobody registered";
    case Strike::Direction:       return "a kind that never flows this way";
    case Strike::Grammar:         return "bytes that are not the layout";
    case Strike::AllowList:       return "a piece the layout does not allow";
    case Strike::Dimensions:      return "a size that is not the object's";
    case Strike::DecodeFailures:  return "pictures the decoder keeps rejecting";
    }
    return "?";
}

Strike StrikeOf(FormatResult r) {
    switch (r) {
    case FormatResult::AllowList:  return Strike::AllowList;
    case FormatResult::Dimensions: return Strike::Dimensions;
    default:                       return Strike::Grammar;
    }
}

// Three strikes end a client, where MTA ends the connection at the first receive error (CLatentReceiver.cpp:48-56): an honest
// encoder never errs, and three keeps one bad frame from costing a player the session.
constexpr int kStrikesToKick = 3;
// The decode failures of a walk that passed that are free in one person's host session: an honest encoder's output never
// fails the engine's decoder, so five bound what a hostile sender can make the host's decoder read.
constexpr int kFreeDecodeFailures = 4;
// The people the counts are kept for (those that ever struck or failed a decode); a full table counts the rest by life.
constexpr size_t kStrikePeopleMax = 256;
// A client's budget of pictures and of picture bytes on the host.
constexpr coop::net::IntentBudget kPictureBudget{8.0f, 4.0f};
constexpr coop::net::IntentBudget kByteBudget{2.0f * 1024 * 1024, 512.0f * 1024};
// The strikes queued for the game thread to count; past this a flood is already at three.
constexpr size_t kStrikeQueueMax = 64;

// ---- the strikes ----

struct StrikeItem {
    int      slot = 0;
    uint32_t gen = 0;
    Strike   why = Strike::Grammar;
};
std::mutex              g_strikeMu;
std::vector<StrikeItem> g_strikeQueue;

std::unordered_map<std::string, StrikeCounts>   g_byGuid;   // game thread: per proved guid, the host session's life
coop::roster_ledger::PerSlotState<StrikeCounts> g_byLife;   // no proved guid, or a full table: the occupant's life

// The counts of the person `slot` holds now.
StrikeCounts& CountsOf(coop::net::Session& s, int slot) {
    return StrikeCountsKeyed(s.ProvedGuidForSlotWithToken(slot, coop::roster_ledger::Get(slot).bornGeneration), slot);
}

// Any thread. The generation is the slot's occupancy at the stream's Begin: a count for a life that ended is dropped.
void PushStrike(int slot, uint32_t gen, Strike why) {
    std::lock_guard<std::mutex> lk(g_strikeMu);
    if (g_strikeQueue.size() < kStrikeQueueMax) g_strikeQueue.push_back(StrikeItem{slot, gen, why});
}

coop::net::RefusalTally g_tally{"object_content"};  // game thread

// ---- what a stream was admitted as ----

struct Rec {
    uint32_t    gen = 0;
    BoardKey    board;
    uint32_t    rev = 0;
    ObjectFacts facts;
    Expected    expected;
};
std::mutex                          g_recMu;
std::unordered_map<uint64_t, Rec>   g_recs;  // by (connection, id): one per admitted stream, gone at its Apply or Aborted

uint64_t RecKey(const B::StreamRef& r) { return (static_cast<uint64_t>(r.connection) << 32) | r.id; }

bool TakeRec(const B::StreamRef& ref, Rec& out, bool erase) {
    std::lock_guard<std::mutex> lk(g_recMu);
    const auto it = g_recs.find(RecKey(ref));
    if (it == g_recs.end()) return false;
    out = it->second;
    if (erase) g_recs.erase(it);
    return true;
}

// ---- the sender's two buckets, on the host ----

struct SlotBuckets {
    uint32_t                gen = 0;
    coop::net::IntentBucket pictures;
    coop::net::IntentBucket bytes;
};
std::mutex  g_bucketMu;
SlotBuckets g_buckets[coop::players::kMaxPeers];

bool TakeBuckets(int slot, uint32_t gen, uint32_t bytes) {
    if (slot < 1 || slot >= coop::players::kMaxPeers) return false;
    const uint64_t now = coop::net::NowMs();
    std::lock_guard<std::mutex> lk(g_bucketMu);
    SlotBuckets& b = g_buckets[slot];
    if (b.gen != gen) {  // the slot's next occupant starts full
        b.gen = gen;
        b.pictures.Reset();
        b.bytes.Reset();
    }
    // Both are taken, or neither: a refused picture spends no bytes.
    if (!b.pictures.Take(kPictureBudget, now)) return false;
    if (!b.bytes.TakeN(kByteBudget, now, static_cast<float>(bytes))) {
        b.pictures.Refund(kPictureBudget);
        return false;
    }
    return true;
}

struct Validated {
    B::BytesPtr bytes;
    DecodedPtr  decoded;
};

// What a refused or failed picture of a client's is answered with: the host's own picture of the object, in the sender's
// send set (a peer keeps no picture of its own to revert to, and reads nothing back at its pen-down), charged to the
// sender's own share of the budget. MTA sends the refused writer the server's value alone, at once (CGame.cpp:2774-2790);
// ours is a queued stream under the lane's budget, one at a time per peer.
void AnswerWithBoard(int slot, BoardKey b) {
    if (slot >= 1) join::Enqueue(slot, b, slot, true);
}

// A copy has ended in one of the ways that are not its applying.
void AfterRefused(const Copy& c) {
    if (c.src >= 0) AnswerWithBoard(c.src, c.board);
    else state::Settle(c.board);
}

void AfterDecodeFailed(const Copy& c) {
    if (c.src < 0) {
        UE_LOGW("object_content: the host's copy of a board (kind %u) did not decode -- left as it is",
                static_cast<unsigned>(c.board.kind));
        state::Settle(c.board);
        return;
    }
    coop::net::Session* const s = Sess();
    if (s) {
        uint8_t& n = CountsOf(*s, c.src).decodeFails;
        if (n < 255) ++n;
        if (n > kFreeDecodeFailures) PushStrike(c.src, c.gen, Strike::DecodeFailures);
    }
    AnswerWithBoard(c.src, c.board);
}

class PictureSink final : public B::Sink {
public:
    // Net thread, under the receiver's table lock: no log, no engine object, no call back into the bulk transfer.
    B::Reason AdmitBegin(const B::StreamRef& ref) override {
        const bool host = IsHost();
        coop::net::Session* const s = Sess();
        const uint32_t gen = host && s ? s->peerGenerationForSlot(ref.slot) : 0;
        B::PictureMeta m;
        if (!B::DecodePictureMeta(ref.meta, m)) {
            if (host) PushStrike(ref.slot, gen, Strike::MalformedMeta);
            return B::Reason::SinkRefused;
        }
        const Adapter* const a = Find(m.kind);
        if (!a) {
            if (host) PushStrike(ref.slot, gen, Strike::UnknownKind);
            return B::Reason::SinkRefused;
        }
        if ((a->directions & (host ? B::kClientToHost : B::kHostToClient)) == 0) {
            if (host) PushStrike(ref.slot, gen, Strike::Direction);
            return B::Reason::SinkRefused;
        }
        // The host numbers the revisions: a client's picture carries none.
        if (host && m.revision != 0) {
            PushStrike(ref.slot, gen, Strike::MalformedMeta);
            return B::Reason::SinkRefused;
        }
        ObjectFacts facts;
        if (!AdmitFacts(host, *a, m.key, facts)) return B::Reason::SinkRefused;  // an object this host has none of
        const uint32_t bound = host && facts.boundBytes > kCeilingBytes ? kCeilingBytes : facts.boundBytes;
        if (ref.totalBytes > bound) return B::Reason::Bound;
        // A kind this peer is only sent what it asked for decides here which ask the stream answers; nobody earns a strike.
        Expected expected;
        if (a->admit && !a->admit(m.key, ref.totalBytes, expected)) return B::Reason::SinkRefused;
        if (host) {
            if (!TakeBuckets(ref.slot, gen, ref.totalBytes)) return B::Reason::Busy;
            if (a->reaches && !a->reaches(ref.slot, m.key)) return B::Reason::SinkRefused;
        }
        std::lock_guard<std::mutex> lk(g_recMu);
        g_recs[RecKey(ref)] = Rec{gen, BoardKey{m.kind, m.key}, m.revision, facts, expected};
        return B::kAdmitted;
    }

    // Worker thread, no game state: the kind's walk of the bytes, before anything decodes them (a kind that decodes off the
    // game thread does it here, and its picture rides to the apply).
    B::Result Validate(const B::StreamRef& ref, const B::Bytes& raw) override {
        Rec rec;
        if (!TakeRec(ref, rec, false)) return {};
        const Adapter* const a = Find(rec.board.kind);
        if (!a) return {};
        // The drill's red (never set in play): the walk passes every picture.
        DecodedPtr decoded;
        const FormatResult fr = dev::Red().structureOff
                                    ? FormatResult::Ok
                                    : a->format(rec.board.key, raw.data(), raw.size(), rec.facts, rec.expected, decoded);
        if (fr != FormatResult::Ok) {
            // On a client the walk is a crash guard on the host's own bytes, never a policy bound.
            if (IsHost()) PushStrike(ref.slot, rec.gen, StrikeOf(fr));
            UE_LOGW("object_content: a picture of kind %u from slot %d failed its structure walk (%s)",
                    static_cast<unsigned>(rec.board.kind), ref.slot, FormatName(fr));
            return {};
        }
        auto v = std::make_shared<Validated>();
        // A kind that decoded off the game thread reads its pixels and never these bytes: no second copy of them rides along.
        if (!decoded) v->bytes = std::make_shared<const B::Bytes>(raw);
        v->decoded = std::move(decoded);
        // Its apply makes a texture (a picture the format decoded, or a kind that decodes inside its apply): the drain lands one such
        // picture a tick.
        const bool heavy = v->decoded != nullptr || a->heavyApply;
        return B::Result{true, std::move(v), heavy};
    }

    // Game thread. False is a failed step: the stream ends sink-refused and Aborted does not follow.
    bool Apply(const B::StreamRef& ref, B::Result& result) override {
        Rec rec;
        if (!TakeRec(ref, rec, true)) return false;
        const Validated* const v = static_cast<const Validated*>(result.data.get());
        if (!v) return false;
        Copy c;
        c.board = rec.board;
        c.rev = IsHost() ? 0 : rec.rev;
        c.bytes = v->bytes;
        c.decoded = v->decoded;
        c.expected = rec.expected;
        c.src = IsHost() ? ref.slot : -1;
        c.gen = rec.gen;
        c.admitted = rec.facts;
        // The drill's hold (never set in play): the host's copy lands a while after it arrived.
        if (!IsHost() && dev::HoldCopy(c)) return true;
        switch (ApplyCopy(c)) {
        case Applied::Done:         return true;
        case Applied::Refused:      return false;
        case Applied::WaitCanvas:   join::Hold(c, join::Why::CanvasOpen); return true;
        case Applied::WaitAnnounce: join::Hold(c, join::Why::WaitAnnounce); return true;
        case Applied::WaitNoObject:
            // A client's object may not be born yet (the stream was admitted for it all the same: AdmitFacts); the host has
            // none, and nothing will bring one.
            if (IsHost()) {
                Refused(ref.slot, "a picture of an object this host has none of");
                return false;
            }
            join::Hold(c, join::Why::NoObject);
            return true;
        }
        return false;
    }

    // Game thread. A stream that ended without its Apply: a refusal at the Begin, a failed walk, a cut link. A client's
    // picture that did not apply is answered with the host's board; a copy of the host's that did not apply opens the gate.
    void Aborted(const B::StreamRef& ref, B::Reason why, B::Result*) override {
        Rec rec;
        if (TakeRec(ref, rec, true) && rec.expected.set) {
            // A stream admitted for an ask that ended without landing: the kind ends the ask.
            const Adapter* const a = Find(rec.board.kind);
            if (a && a->hooks.onStreamFailed) a->hooks.onStreamFailed(rec.board.key, rec.expected);
        }
        B::PictureMeta m;
        if (!B::DecodePictureMeta(ref.meta, m)) return;
        const BoardKey b{m.kind, m.key};
        if (why == B::Reason::Leaving || why == B::Reason::World) {
            if (!IsHost()) state::Settle(b);
            return;
        }
        if (IsHost()) {
            Refused(ref.slot, B::ReasonName(why));
            AnswerWithBoard(ref.slot, b);
        } else {
            state::Settle(b);
            dev::Note(dev::Event(dev::Seen::CopyEnded, m.kind, m.key));
        }
    }
};
PictureSink g_sink;

}  // namespace

bool Register() { return B::RegisterType(B::PictureSpec(&g_sink)); }

bool AdmitFacts(bool host, const Adapter& a, Key key, ObjectFacts& out) {
    if (a.facts(key, out)) return true;
    if (host) return false;
    out = ObjectFacts{};
    out.boundBytes = kCeilingBytes;
    return true;
}

StrikeCounts& StrikeCountsKeyed(const std::string& guid, int slot) {
    if (!guid.empty()) {
        const auto it = g_byGuid.find(guid);
        if (it != g_byGuid.end()) return it->second;
        if (g_byGuid.size() < kStrikePeopleMax) return g_byGuid[guid];
    }
    return g_byLife[slot];
}

void ForgetStrikeCounts() { g_byGuid.clear(); }

Applied ApplyCopy(const Copy& c) {
    const Adapter* const a = Find(c.board.kind);
    // The host's copy waits for the host's announce of its revision: a bulk stream reaches this peer before the reliable
    // inbox, so the claim rows the host sent ahead of the picture may not be mirrored yet, and the announce travels behind
    // them on the ordered Default lane. Every apply of a held copy passes here too. A kind with no claim key is never
    // announced and applies on receipt. MTA sends element data inline in its one ordered join stream (CGame.cpp:1371-1500), so
    // nothing arrives early; ours orders by the Default lane's announce.
    if (c.src < 0 && (!a || Announces(*a)) && !state::Heard(c.board, c.rev)) return Applied::WaitAnnounce;
    void* const obj = a ? a->resolve(c.board.key) : nullptr;
    if (!obj) return Applied::WaitNoObject;
    if (c.src >= 0) {
        // The host: the writer rule, and the object still what the stream was admitted against.
        if (a->mayWrite && !a->mayWrite(c.board.key, c.src)) {
            Refused(c.src, "not the writer of the object");
            dev::Note(dev::Event(dev::Seen::Refused, c.board.kind, c.board.key, c.src, 0, dev::kRefuseNotWriter));
            AfterRefused(c);
            return Applied::Refused;
        }
        if (a->judge && !a->judge(obj, c.admitted)) {
            Refused(c.src, "the object's type or size is no longer the stream's");
            dev::Note(dev::Event(dev::Seen::Refused, c.board.kind, c.board.key, c.src, 0, dev::kRefuseObject));
            AfterRefused(c);
            return Applied::Refused;
        }
    }
    // An Apply never opens a canvas while a local one is open on the object: it waits, and lands when that one closes.
    if (a->canvasOpen && a->canvasOpen(obj)) return Applied::WaitCanvas;
    Landing landing;
    landing.bytes = c.bytes ? c.bytes->data() : nullptr;   // null for a picture the format decoded: the kind reads `decoded`
    landing.len = c.bytes ? c.bytes->size() : 0;
    landing.decoded = c.decoded.get();
    landing.expected = &c.expected;
    landing.rev = c.rev;
    switch (a->apply(obj, landing)) {
    case ApplyOutcome::Applied: {
        uint32_t rev = c.rev;
        if (c.src >= 0) {
            rev = state::Bump(c.board);
            state::MarkChanged(c.board, c.src);
            // The drill's red on the host (never set in play): the client's bytes are the board's copy, not a re-encode.
            if (dev::Red().relayRaw) state::Cache(c.board, c.bytes, rev, coop::net::NowMs());
        } else if (Announces(*a)) {
            state::NoteApplied(c.board, c.rev);   // only an announced kind has a revision to be at
        }
        dev::Event applied(dev::Seen::Applied, c.board.kind, c.board.key, c.src, rev);
        applied.bytes = landing.bytes;
        applied.len = landing.len;
        dev::Note(applied);
        return Applied::Done;
    }
    case ApplyOutcome::Refused:
        Refused(c.src, "the object refused the picture");
        dev::Note(dev::Event(dev::Seen::Refused, c.board.kind, c.board.key, c.src, 0, dev::kRefuseObject));
        AfterRefused(c);
        return Applied::Refused;
    case ApplyOutcome::DecodeFailed:
        Refused(c.src, "a picture that passed its walk did not decode");
        dev::Note(dev::Event(dev::Seen::Refused, c.board.kind, c.board.key, c.src, 0, dev::kRefuseDecode));
        AfterDecodeFailed(c);
        return Applied::Refused;
    }
    return Applied::Refused;
}

void DrainStrikes() {
    std::vector<StrikeItem> take;
    {
        std::lock_guard<std::mutex> lk(g_strikeMu);
        if (g_strikeQueue.empty()) return;
        take.swap(g_strikeQueue);
    }
    coop::net::Session* const s = Sess();
    if (!s || !IsHost()) return;
    for (const StrikeItem& it : take) {
        if (it.slot < 1 || it.slot >= coop::players::kMaxPeers || s->peerGenerationForSlot(it.slot) != it.gen) continue;
        uint8_t& n = CountsOf(*s, it.slot).strikes;
        if (n < 255) ++n;
        UE_LOGW("object_content: slot %d earned strike %u of %d (%s)", it.slot, static_cast<unsigned>(n), kStrikesToKick,
                StrikeName(it.why));
        dev::Note(dev::Event(dev::Seen::Struck, 0, 0, it.slot, n, static_cast<uint32_t>(it.why) + 1));
        // The drill's red (never set in play): the third strike ends nobody.
        if (n >= kStrikesToKick && !dev::Red().strikeOff) {
            dev::Note(dev::Event(dev::Seen::Kicked, 0, 0, it.slot, n));
            s->KickWithToken(it.slot, it.gen, coop::net::EndReason::MalformedPicture,
                             "three malformed pictures");
        }
    }
}

void FlushTally(uint64_t) { g_tally.Flush(coop::net::RefusalTally::Clock::now()); }

}  // namespace sink

// A refusal an honest player can cause: said once per window, with each sender's count.
void Refused(int slot, const char* why) {
    sink::g_tally.Note(static_cast<uint8_t>(slot < 0 ? 0 : slot), why, coop::net::RefusalTally::Clock::now());
}

}  // namespace detail
}  // namespace coop::object_content
