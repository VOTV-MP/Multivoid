// coop/content_fetch/fetch_selftest_wire.cpp -- the selftest's cases of the sink, of the host's serve object, and of a
// client's table and a host's serve object wired to each other, message by message, for the rule the module rests on:
// one ask gets exactly one answer.

#include "fetch_selftest.h"
#include "fetch_serve.h"
#include "fetch_sink.h"

#include "coop/net/bulk/file_type.h"
#include "coop/net/sha256.h"

#include <algorithm>

namespace coop::content_fetch::selftest {
namespace {

namespace B = coop::net::bulk;

// ---- the sink, over a table of its own ----

Checked CheckMade(const Id&, const uint8_t* bytes, size_t len) {
    if (len != 0 && bytes[0] == 'x') return Checked{nullptr, "the made-up kind's rule"};
    return Checked{Product(), nullptr};
}
Landed LandMade(const Id&, void*) { return Landed::Kept; }
uint32_t SizeOfMade(const Id&) { return 0; }
B::BytesPtr BytesOfMade(const Id&) { return nullptr; }
std::vector<Id> g_kept;   // what the sink gave to be kept
void KeepMade(const Id& id, std::vector<uint8_t> bytes) {
    if (bytes.size() == kSize) g_kept.push_back(id);
}

B::StreamRef RefOf(uint32_t stream, const Id& id, const B::Bytes& raw) {
    B::StreamRef ref;
    ref.connection = 7;
    ref.id = stream;
    ref.type = B::kTypeFile;
    ref.totalBytes = ref.rawBytes = static_cast<uint32_t>(raw.size());
    B::FileMeta meta;
    meta.kind = kA;
    std::memcpy(meta.id, id.data(), id.size());
    B::EncodeFileMeta(meta, ref.meta);
    return ref;
}

}  // namespace

void TestSink(Checker& check) {
    Client c;
    KindRows kinds;
    KindRow row{kA, 1u << 20, &CheckMade, &LandMade, nullptr, &SizeOfMade, &BytesOfMade};
    check(kinds.Set(row) && !kinds.Set(row) && kinds.Find(kA) && !kinds.Find(kB), "a kind registers once");
    {
        ue_wrap::log::Capture held;   // the refusal says its line on purpose
        KindRow big = row;
        big.number = kB;
        big.largest = B::kFileMaxBytes + 1;
        check(!kinds.Set(big) && !kinds.Find(kB) && held.Count(ue_wrap::log::Level::Error) == 1,
              "a kind whose largest file the wire cannot carry is said and does not register");
        big.largest = B::kFileMaxBytes;
        check(kinds.Set(big) && kinds.Find(kB), "one of the File type's own ceiling registers");
    }
    g_kept.clear();
    FileSink sink(c.t, kinds, &KeepMade);
    const B::Bytes good(kSize, 'g'), bad(kSize, 'x');
    Id goodId{}, badId{};
    check(coop::net::Sha256(good.data(), good.size(), goodId.data()) && coop::net::Sha256(bad.data(), bad.size(), badId.data()),
          "the made-up files hash");
    uint32_t stream = 0;
    // Asks for `id`, begins a stream of `raw` under it and judges it; a failed judge ends it as the receiver does.
    const auto run = [&](const Id& id, const B::Bytes& raw) {
        c.t.Disconnect();
        const B::StreamRef ref = RefOf(++stream, id, raw);
        if (!c.Ask(id) || sink.AdmitBegin(ref) != B::kAdmitted) return false;
        B::Result result = sink.Validate(ref, raw);
        if (result.ok) return sink.Apply(ref, result) && !result.heavyApply;
        sink.Aborted(ref, B::Reason::SinkRefused, nullptr);
        return false;
    };
    check(run(goodId, good) && c.t.Outstanding() == 1, "a stream that passes is handed to the table");
    c.Land();
    check(c.landed.size() == 1, "and lands there");
    check(!run(goodId, bad) && c.t.Refused(kA, goodId) && c.Said(Told::Refused, "the bytes do not hash to the id asked for") == 1,
          "bytes that do not hash to the id asked for refuse it");
    check(!run(badId, bad) && c.t.Refused(kA, badId) && c.Said(Told::Refused, "the made-up kind's rule") == 1,
          "the kind's refusal is told with its rule");
    check(g_kept.size() == 1 && g_kept[0] == goodId, "only the bytes that passed were given to be kept");
    {
        g_kept.clear();
        c.t.Disconnect();
        const B::StreamRef forgotten = RefOf(++stream, goodId, good);
        const bool begun = c.Ask(goodId) && sink.AdmitBegin(forgotten) == B::kAdmitted;
        c.t.Forget(kA, goodId);
        check(begun && sink.Validate(forgotten, good).ok && g_kept.size() == 1, "a file nobody wants any more is kept too");
        c.t.Disconnect();
        g_kept.clear();
        // The drill's reds: what they let through is proven by nothing and is not kept.
        const B::Bytes other(kSize, 'o');
        sink.SetIdcheckOff(true);
        check(run(goodId, other) && g_kept.empty(), "with the hash not compared nothing is kept");
        sink.SetIdcheckOff(false);
        c.t.Disconnect();
        c.t.SetWantcheckOff(true);
        const B::StreamRef unasked = RefOf(++stream, goodId, good);
        check(sink.AdmitBegin(unasked) == B::kAdmitted && sink.Validate(unasked, good).ok && g_kept.empty(),
              "a stream no ask names is not kept");
        c.t.SetWantcheckOff(false);
        c.t.Disconnect();
    }

    for (uint8_t r = 1; r <= B::kReasonMax; ++r) {
        c.t.Disconnect();
        c.Said(Told::Retried, rule::kBroken);
        const B::Reason why = static_cast<B::Reason>(r);
        const B::StreamRef ref = RefOf(++stream, goodId, good);
        const bool begun = c.Ask(goodId) && sink.AdmitBegin(ref) == B::kAdmitted;
        sink.Aborted(ref, why, nullptr);
        const bool gone = why == B::Reason::World || why == B::Reason::Leaving;
        check(begun && c.t.Records() == 0 && c.Said(Told::Retried, rule::kBroken) == (gone ? 0 : 1) &&
                  c.t.Outstanding() == (gone ? 1u : 0u),
              "an ended stream is a fault of the file's unless the world or the peer went");
    }
    c.t.Disconnect();
    sink.Aborted(RefOf(++stream, goodId, good), B::Reason::Crc, nullptr);
    check(c.Said(Told::Retried, rule::kBroken) == 0, "an end with no record changes nothing");

    B::StreamRef ref = RefOf(++stream, goodId, good);
    bool everyByte = c.Ask(goodId);
    for (unsigned i = 33; i < B::kMetaBytes; ++i) {
        ref.meta[i] = 1;
        B::FileMeta out;
        everyByte = everyByte && !B::DecodeFileMeta(ref.meta, out) && sink.AdmitBegin(ref) == B::Reason::SinkRefused;
        ref.meta[i] = 0;
    }
    check(everyByte && sink.AdmitBegin(ref) == B::kAdmitted, "a meta with any pad byte set is refused and leaves the ask");
    const B::TypeSpec spec = B::FileSpec(&sink);
    check(spec.type == B::kTypeFile && spec.directions == B::kHostToClient && !spec.allowDeflate && !spec.emptyAllowed &&
              !spec.preWorld && spec.priority == 1 && spec.maxBytes == (16u << 20),
          "the File type is the host's, whole and bounded");
}

// ---- the host ----

namespace {

template <typename T>
bool Among(const std::vector<T>& all, const T& one) {
    return std::find(all.begin(), all.end(), one) != all.end();
}

struct Host {
    struct Stream {
        int      slot = 0;
        uint32_t epoch = 0;
        FileKey  file;
    };
    FetchServe          s;
    std::vector<Stream> started;
    std::vector<std::pair<FileKey, DenyWhy>> denies;
    bool has = true, sends = true, room = true;
    std::vector<Id> unfit;       // the files the upload share has no room for
    std::vector<uint8_t> gives;  // the kinds whose files are given out; none named: every kind's
    std::vector<std::pair<FileKey, Ready>> states;  // the made-up kind's reads; a file not named here is ready
    int  turns = -1;      // how many streams the upload share still lets start; -1: any number
    uint32_t reads = 0;   // how often the bytes were taken
    uint32_t charges = 0;
    struct Release {
        uint32_t charge = 0;
        uint64_t startMs = 0, endMs = 0;
    };
    std::vector<Release> releases;

    Host() {
        FetchServe::Calls calls;
        calls.known = [](uint8_t kind) { return kind == kA || kind == kB; };
        calls.sizeOf = [this](uint8_t kind, const Id&) { return has && (gives.empty() || Among(gives, kind)) ? kSize : 0u; };
        calls.bytesOf = [this](uint8_t, const Id&) -> B::BytesPtr {
            ++reads;
            return std::make_shared<const B::Bytes>(kSize, 'g');
        };
        calls.readyOf = [this](uint8_t kind, const Id& id) {
            for (const auto& [file, ready] : states)
                if (file == FileKey{kind, id}) return ready;
            return Ready::Yes;
        };
        calls.deny = [this](int, uint8_t kind, const Id& id, DenyWhy why) { denies.emplace_back(FileKey{kind, id}, why); };
        calls.allows = [this](uint64_t, int, uint8_t, const Id& id, size_t) {
            return room && turns != 0 && !Among(unfit, id);
        };
        calls.spend = [this](uint64_t, int, uint8_t, const Id&, size_t) {
            if (turns > 0) --turns;
            return ++charges;
        };
        calls.delivered = [this](int, uint32_t charge, uint64_t startMs, uint64_t endMs) {
            releases.push_back(Release{charge, startMs, endMs});
        };
        calls.start = [this](int slot, uint32_t epoch, uint8_t kind, const Id& id, const B::BytesPtr&) {
            if (sends) started.push_back(Stream{slot, epoch, FileKey{kind, id}});
            return sends;
        };
        s.SetCalls(std::move(calls));
    }
    void GivesOnly(uint8_t kind) { gives.assign(1, kind); }
    void Reads(std::vector<std::pair<FileKey, Ready>> now) { states = std::move(now); }
    void NoRoomFor(const Id& id) { unfit.push_back(id); }
    void End(const Stream& st, bool delivered, uint64_t now = 600) {
        s.StreamEnded(st.slot, st.epoch, st.file.kind, st.file.id, delivered, now);
    }
    // One first answer of `id`, over and delivered.
    void Answer(const Id& id, uint64_t now) {
        s.OnWant(1, kA, id);
        s.Tick(now);
        for (const Stream& st : started) End(st, true);
        started.clear();
    }
};

}  // namespace

void TestHost(Checker& check) {
    using Answer = FetchServe::Answer;
    Host h;
    check(h.s.OnWant(1, 5, Mk(1)) == Answer::UnknownKind && h.s.OnWant(0, kA, Mk(1)) == Answer::NotAPeer && h.denies.empty(),
          "an unknown kind and no peer are dropped with no answer");
    h.has = false;
    check(h.s.OnWant(1, kA, Mk(1)) == Answer::Denied && h.denies.size() == 1 && h.denies[0].second == DenyWhy::NeverAnnounced,
          "an id the host does not give out is denied");
    h.has = true;
    check(h.s.OnWant(1, kA, Mk(1)) == Answer::Queued && h.s.OnWant(1, kA, Mk(1)) == Answer::Duplicate && !h.s.IsServing(kA, Mk(1)),
          "a second ask for a queued id is dropped, and a queued id holds no bytes");
    h.has = false;
    h.s.Tick(100);
    check(h.denies.size() == 2 && h.denies.back().second == DenyWhy::NoLongerKept && h.s.Queued(1) == 0,
          "an id gone while queued is denied when its turn comes");
    h.has = true;
    for (uint16_t n = 0; n < FetchServe::kQueuePerSlot; ++n) h.s.OnWant(1, kA, Mk(n));
    check(h.s.OnWant(1, kA, Mk(500)) == Answer::QueueFull && h.denies.size() == 2, "an ask past the queue is dropped");
    h.room = false;
    h.s.Tick(100);
    h.s.Tick(101);
    check(h.s.InFlight(1) == 0 && h.reads == 0, "nothing starts past the upload share, and no bytes are taken while it holds");
    h.room = true;
    h.s.Tick(100);
    check(h.s.InFlight(1) == 2 && h.started.size() == 2 && h.reads == 2, "two are in the sender, their bytes taken once each");
    check(h.s.IsServing(kA, Mk(0)) && !h.s.IsServing(kB, Mk(0)) && !h.s.IsServing(kA, Mk(2)),
          "only an id on its way holds its bytes, under its own kind");
    check(h.s.OnWant(1, kA, Mk(0)) == Answer::Queued && h.s.OnWant(1, kA, Mk(0)) == Answer::Duplicate &&
              h.s.OnWant(1, kA, Mk(1)) == Answer::Queued,
          "an ask for one on its way is marked on its flight, a second such ask is dropped");
    const size_t queuedBefore = h.s.Queued(1);
    h.End(h.started[0], true);
    check(h.s.Queued(1) == queuedBefore + 1 && h.denies.size() == 2, "a delivered end queues a marked ask once more");
    check(h.releases.size() == 1 && h.releases[0].charge == 1 && h.releases[0].startMs == 100 && h.releases[0].endMs == 600,
          "a delivered end tells the upload share which charge took how long");
    h.End(h.started[1], false);
    check(h.releases.size() == 1, "an undelivered end tells it nothing");
    check(h.denies.size() == 3 && h.denies.back().second == DenyWhy::SendFailed && h.s.Queued(1) == queuedBefore + 1,
          "a stream that is not delivered is denied once, marked or not, and is not queued");
    h.sends = false;
    h.s.Tick(100);
    check(h.s.InFlight(1) == 0 && h.s.Queued(1) == 0, "a sender that takes nothing answers every ask with a denial");
    h.sends = true;
    h.s.OnWant(1, kA, Mk(600));
    h.s.Tick(100);
    const Host::Stream late = h.started.back();
    const size_t denied = h.denies.size();
    h.s.PeerLeft(1);
    h.End(late, false);
    check(h.denies.size() == denied && h.s.InFlight(1) == 0, "nothing is owed to a slot that left");

    h.started.clear();
    uint64_t now = 1000;
    const Id r = Mk(700);
    h.Answer(r, now);
    for (uint32_t n = 0; n < FetchServe::kRepeatBurst; ++n) h.Answer(r, now);
    h.s.OnWant(1, kA, r);
    h.s.OnWant(1, kA, Mk(701));
    h.s.Tick(now);
    check(h.started.size() == 1 && h.started[0].file.id == Mk(701) && h.s.Queued(1) == 1,
          "a repeat past the burst waits, and a first ask goes ahead of it");
    h.s.Tick(now + FetchServe::kRepeatRefillMs - 1);
    check(h.started.size() == 1, "no token before 5 s");
    h.s.Tick(now + FetchServe::kRepeatRefillMs);
    check(h.started.size() == 2 && h.started[1].file.id == r, "one repeat per 5 s");
    h.s.OnWant(1, kA, Mk(702));
    h.s.WorldChange();
    check(h.s.Queued(1) == 1 && h.s.InFlight(1) == 2, "a world change keeps what is asked, to be answered");

    // The share lets one stream start at a time, and three guests wait for it.
    Host g;
    for (uint16_t n = 0; n < 3; ++n)
        for (int slot = 1; slot <= 3; ++slot) g.s.OnWant(slot, kA, Mk(static_cast<uint16_t>(100 * slot + n)));
    std::vector<int> turnsOf;
    for (uint64_t at = 100; at < 106; ++at) {
        g.turns = 1;
        g.s.Tick(at);
        for (const Host::Stream& st : g.started) {
            turnsOf.push_back(st.slot);
            g.End(st, true, at);
        }
        g.started.clear();
    }
    check(turnsOf == std::vector<int>({1, 2, 3, 1, 2, 3}), "a free turn goes to the guest after the one served last");

    // An id given out under one kind is not served under another, not even while it is on its way.
    Host o;
    o.GivesOnly(kA);
    check(o.s.OnWant(1, kB, Mk(1)) == Answer::Denied && o.denies.size() == 1 && o.denies[0].first.kind == kB &&
              o.denies[0].second == DenyWhy::NeverAnnounced,
          "an id asked under a kind that does not give it out is denied");
    o.s.OnWant(1, kA, Mk(1));
    o.s.Tick(100);
    check(o.started.size() == 1 && o.started[0].file.kind == kA && o.s.OnWant(1, kB, Mk(1)) == Answer::Denied &&
              o.denies.size() == 2 && !o.s.IsServing(kB, Mk(1)),
          "on its way under its own kind, it is still denied under the other");
}

// A kind that reads a file before it can hand it over.
void TestReady(Checker& check) {
    const Id a = Mk(1), b = Mk(2), c = Mk(3), d = Mk(4);
    Host h;
    h.Reads({{FileKey{kA, a}, Ready::Reading}});
    for (const Id& id : {a, b, c, d}) h.s.OnWant(1, kA, id);
    h.s.Tick(100);
    check(h.started.size() == 2 && h.started[0].file.id == b && h.started[1].file.id == c && h.s.Queued(1) == 2 &&
              h.reads == 2 && h.denies.empty(),
          "a file still being read is stepped over, its bytes not taken, and the next asks are served");
    h.End(h.started[0], true);
    h.Reads({});
    h.s.Tick(101);
    check(h.started.size() == 3 && h.started[2].file.id == a && h.s.Queued(1) == 1,
          "once read it is served, ahead of the asks made after it");

    Host g;
    g.Reads({{FileKey{kA, a}, Ready::Gone}});
    g.s.OnWant(1, kA, a);
    g.s.OnWant(1, kA, b);
    g.s.Tick(100);
    check(g.denies.size() == 1 && g.denies[0].first.id == a && g.denies[0].second == DenyWhy::NoLongerKept &&
              g.started.size() == 1 && g.started[0].file.id == b && g.s.Queued(1) == 0 && g.reads == 1,
          "a file gone before its bytes were read is denied as no longer kept, and the next is served");

    Host u;
    u.Reads({{FileKey{kA, a}, Ready::Reading}});
    u.NoRoomFor(a);
    u.s.OnWant(1, kA, a);
    u.s.OnWant(1, kA, b);
    u.s.Tick(100);
    check(u.started.size() == 1 && u.started[0].file.id == b && u.s.Queued(1) == 1,
          "a file still being read that the share has no room for does not stop the next");

    // Repeats: b has been sent once, so asked again it goes behind the first asks, and is stepped over like them.
    Host r;
    r.Answer(a, 1000);
    r.Answer(b, 1000);
    r.Reads({{FileKey{kA, c}, Ready::Reading}, {FileKey{kA, a}, Ready::Reading}});
    r.s.OnWant(1, kA, a);
    r.s.OnWant(1, kA, b);
    r.s.OnWant(1, kA, c);
    r.s.OnWant(1, kA, d);
    r.s.Tick(1000);
    check(r.started.size() == 2 && r.started[0].file.id == d && r.started[1].file.id == b && r.s.Queued(1) == 2,
          "first asks go ahead of repeats, and either kind still being read is stepped over");
    for (const Host::Stream& st : r.started) r.End(st, true);
    r.started.clear();
    r.Reads({});
    r.s.Tick(1001);
    check(r.started.size() == 2 && r.started[0].file.id == c && r.started[1].file.id == a && r.s.Queued(1) == 0,
          "read, the first ask still goes ahead of the older repeat");
}

// ---- both sides wired to each other ----

namespace {

struct Pair {
    Client c;
    Host   h;
    std::vector<uint64_t> begun;   // the client's stream of h.started[i]
    size_t sentWants = 0, sentDenies = 0;

    void Wants() {
        for (; sentWants < c.wants.size(); ++sentWants) h.s.OnWant(1, c.wants[sentWants].kind, c.wants[sentWants].id);
    }
    void Begin() {
        while (begun.size() < h.started.size()) {
            const Host::Stream st = h.started[begun.size()];
            if (c.Admit(st.file.id, kSize, st.file.kind)) {
                begun.push_back(c.stream);
                continue;
            }
            h.started.erase(h.started.begin() + static_cast<std::ptrdiff_t>(begun.size()));
            h.End(st, false);
        }
    }
    void Finish() {
        for (size_t i = 0; i < begun.size(); ++i) h.End(h.started[i], c.t.Arrived(begun[i], Product()));
        h.started.erase(h.started.begin(), h.started.begin() + static_cast<std::ptrdiff_t>(begun.size()));
        begun.clear();
    }
    void Denies() {
        for (; sentDenies < h.denies.size(); ++sentDenies)
            c.t.Denied(h.denies[sentDenies].first.kind, h.denies[sentDenies].first.id, h.denies[sentDenies].second, c.now);
    }
    // Ticks of both sides at the clock's time until nothing more can happen.
    void Run() {
        for (int i = 0; i < 64; ++i) {
            c.Pump();
            Wants();
            h.s.Tick(c.now);
            Begin();
            Finish();
            Denies();
            c.Land();
        }
    }
    bool Settled() const {
        return c.t.Entries() == 0 && c.t.Records() == 0 && h.s.Queued(1) == 0 && h.s.InFlight(1) == 0;
    }
};

enum class At { Queued, Begun, Whole };

}  // namespace

void TestPair(Checker& check) {
    const Id a = Mk(1);
    for (const At at : {At::Queued, At::Begun, At::Whole}) {
        for (const bool off : {false, true}) {
            Pair p;
            p.c.t.Need(kA, a, kSize);
            p.c.Pump();
            p.Wants();
            if (at != At::Queued) {
                p.h.s.Tick(p.c.now);
                p.Begin();
            }
            if (at == At::Whole) p.Finish();
            if (off) {
                p.c.Pump(kShut);
                if (at != At::Whole) p.c.Land(kShut);   // a whole answer's turn to land has not come
                p.c.Pump();
            } else {
                p.c.t.Forget(kA, a);
                p.c.t.Need(kA, a, kSize);
                p.c.Pump();
            }
            p.Run();
            check(p.c.landed.size() == 1 && p.c.wants.size() == 1 && p.Settled() && p.h.denies.empty(),
                  "an ask switched off and on, or forgotten and wanted again, is answered once and lands once");
        }
    }
    {
        // The next ask reaches the host before the End of the stream that answered the last one.
        Pair p;
        p.c.answer = Landed::NoRoom;
        p.c.t.Need(kA, a, kSize);
        p.c.Pump();
        p.Wants();
        p.h.s.Tick(p.c.now);
        p.Begin();
        const bool whole = p.begun.size() == 1 && p.c.t.Arrived(p.begun[0], Product());
        p.c.Land();
        p.c.answer = Landed::Kept;
        p.c.t.RoomCame(kA);
        p.c.Pump();
        p.Wants();
        if (whole) p.h.End(p.h.started[0], true);
        p.h.started.clear();
        p.begun.clear();
        p.Run();
        check(whole && p.c.landed.size() == 2 && p.c.wants.size() == 2 && p.Settled() && p.h.denies.empty(),
              "an ask that overtakes the End of the last stream is served after it");
    }
    {
        Pair p;
        p.c.t.Need(kA, a, kSize);
        p.c.Pump();
        p.Wants();
        p.h.s.Tick(p.c.now);
        p.Begin();
        p.Finish();
        p.c.Land(kShut);
        p.Run();
        check(p.c.landed.size() == 1 && p.c.wants.size() == 2 && p.Settled(), "a whole answer whose turn came while off is asked again");
    }
    {
        // Downloads switched off between the ask and its stream's Begin, three times: as often as a fault refuses an id.
        Pair p;
        p.c.t.Need(kA, a, kSize);
        bool stopped = true;
        for (size_t n = 1; n <= FetchTable::kFaultsMax; ++n) {
            p.c.Pump();
            p.Wants();
            p.c.Pump(kShowNone);
            p.h.s.Tick(p.c.now);
            p.Begin();
            p.c.Pump();   // on again before the host's denial is here: the ask is still out
            stopped = stopped && p.c.wants.size() == n && p.c.t.Outstanding() == 1 && p.c.t.Records() == 0;
            p.c.Pump(kShowNone);
            p.Denies();
            p.c.Pump(kShowNone);
            stopped = stopped && p.c.wants.size() == n && p.c.t.Waiting() == 1 && p.c.t.Outstanding() == 0 &&
                      p.c.Said(Told::Denied, rule::kSwitchedOff) == 1;
        }
        check(stopped && !p.c.t.Refused(kA, a) && p.c.t.CountsOf(kA).asked == 0 && p.c.t.CountsOf(kA).failed == 0,
              "a stream that begins with downloads off is refused: no fault, no second ask while they are off");
        p.Run();
        check(p.c.landed.size() == 1 && p.c.wants.size() == FetchTable::kFaultsMax + 1u && p.Settled(),
              "and with downloads on again it is asked for at once, and lands");
    }
    {
        Pair p;
        p.c.t.Need(kA, a, kSize);
        p.c.Pump();
        p.Wants();
        p.c.t.WorldChange();
        p.c.t.Need(kA, a, kSize);
        p.Run();
        check(p.c.landed.size() == 1 && p.c.wants.size() == 2 && p.Settled() && p.h.denies.empty(),
              "a queued answer meets the ask made after a world change");
    }
    {
        Pair p;
        p.c.t.Need(kA, a, kSize);
        p.c.Pump();
        p.Wants();
        p.h.s.Tick(p.c.now);
        p.Begin();
        p.c.t.WorldChange();
        p.c.t.Need(kA, a, kSize);
        p.c.Pump();
        p.Wants();
        p.Finish();
        p.Denies();
        check(p.c.landed.empty() && p.c.t.Waiting() == 1 && p.c.t.Outstanding() == 0,
              "a stream of the world gone ends refused, and the new ask is denied, not left out");
        p.Run();
        check(p.c.landed.size() == 1 && p.Settled(), "and is asked for again at once: no fault of the file's");
    }
    {
        Pair p;
        for (uint16_t n = 0; n < 30; ++n) p.c.t.Need(kA, Mk(n), kSize);
        p.Run();
        check(p.c.landed.size() == 30, "thirty first asks land");
        p.c.landed.clear();
        for (uint16_t n = 0; n < 30; ++n) p.c.t.Need(kA, Mk(n), kSize);
        p.Run();
        check(p.c.landed.size() == FetchServe::kRepeatBurst, "eight repeats at once");
        bool onePerFive = true;
        for (size_t got = FetchServe::kRepeatBurst + 1; got <= 30; ++got) {
            p.c.now += FetchServe::kRepeatRefillMs;
            p.Run();
            onePerFive = onePerFive && p.c.landed.size() == got;
        }
        check(onePerFive && p.Settled() && p.h.denies.empty(), "then one per 5 s until all thirty land, none denied");
    }
}

}  // namespace coop::content_fetch::selftest
