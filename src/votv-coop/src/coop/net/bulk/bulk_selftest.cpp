// coop/net/bulk/bulk_selftest.cpp -- the un-gated selftest of the bulk transfer, run once per session start (shape:
// coop/net/stream_slot_selftest.cpp). No honest run refuses a Begin, replays an id, loses a connection mid-stream or
// stops with a result pending, so the receiver's record machine is driven through those events here on pinned
// sequences, with a sink that counts every call, and the sender and receiver are wired to each other in memory for the
// roundtrips. The invariant checked everywhere: each Begin that passed the id check and named a registered type got
// exactly one Apply or Aborted, and the sender was sent the End its stream is owed.

#include "coop/net/bulk/bulk_selftest.h"

#include "coop/net/bulk/bulk_receive.h"
#include "coop/net/bulk/bulk_send.h"
#include "coop/net/bulk/bulk_worker.h"
#include "coop/net/crc32.h"
#include "ue_wrap/core/log.h"

#include <algorithm>
#include <cstring>
#include <future>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace coop::net::bulk {
namespace {

constexpr TypeId kSave = 0;   // host to client, preWorld, may be empty, no deflate
constexpr TypeId kPic = 1;    // both ways, deflates, needs the world
constexpr TypeId kBigA = 2;   // two types that each fit the client budget alone and not together
constexpr TypeId kBigB = 3;
constexpr TypeId kLow = 4;    // priority 2

struct Checker {
    int pass = 0;
    int total = 0;
    void operator()(bool ok, const char* what) {
        ++total;
        if (ok) {
            ++pass;
            return;
        }
        UE_LOGE("bulk selftest FAIL: %s", what);
    }
};

uint64_t KeyOf(const StreamRef& r) { return (static_cast<uint64_t>(r.connection) << 32) | r.id; }

// A sink that counts every call per stream and can be told to refuse each step.
class TestSink : public Sink {
public:
    Reason admit = kAdmitted;
    bool   validateOk = true;
    bool   applyOk = true;

    Reason AdmitBegin(const StreamRef& r) override {
        std::lock_guard<std::mutex> lk(mu_);
        ++admits_[KeyOf(r)];
        return admit;
    }
    Result Validate(const StreamRef& r, const Bytes& raw) override {
        std::lock_guard<std::mutex> lk(mu_);
        sizes_[KeyOf(r)] = {raw.size(), Crc32(raw.data(), raw.size())};
        Result res;
        res.ok = validateOk;
        res.data = std::make_shared<int>(1);
        return res;
    }
    bool Apply(const StreamRef& r, Result&) override {
        std::lock_guard<std::mutex> lk(mu_);
        ++applies_[KeyOf(r)];
        return applyOk;
    }
    void Aborted(const StreamRef& r, Reason why, Result* finished) override {
        std::lock_guard<std::mutex> lk(mu_);
        ++aborts_[KeyOf(r)];
        why_[KeyOf(r)] = why;
        hadResult_[KeyOf(r)] = finished != nullptr && finished->data != nullptr;
    }
    int Admits(uint64_t k) { std::lock_guard<std::mutex> lk(mu_); return admits_[k]; }
    int Applies(uint64_t k) { std::lock_guard<std::mutex> lk(mu_); return applies_[k]; }
    int Aborts(uint64_t k) { std::lock_guard<std::mutex> lk(mu_); return aborts_[k]; }
    int Terminal(uint64_t k) { return Applies(k) + Aborts(k); }
    bool AbortedWith(uint64_t k, Reason why) { std::lock_guard<std::mutex> lk(mu_); return aborts_[k] == 1 && why_[k] == why; }
    bool AbortHadResult(uint64_t k) { std::lock_guard<std::mutex> lk(mu_); return hadResult_[k]; }
    std::pair<size_t, uint32_t> Seen(uint64_t k) { std::lock_guard<std::mutex> lk(mu_); return sizes_[k]; }

private:
    std::mutex mu_;
    std::map<uint64_t, int> admits_, applies_, aborts_;
    std::map<uint64_t, Reason> why_;
    std::map<uint64_t, bool> hadResult_;
    std::map<uint64_t, std::pair<size_t, uint32_t>> sizes_;
};

TypeSpec Spec(TypeId type, uint32_t maxBytes, uint32_t maxRaw, bool deflate, uint8_t dirs, bool empty, bool preWorld,
              uint8_t priority, Sink* sink) {
    TypeSpec s;
    s.type = type;
    s.maxBytes = maxBytes;
    s.maxRawBytes = maxRaw;
    s.allowDeflate = deflate;
    s.directions = dirs;
    s.emptyAllowed = empty;
    s.preWorld = preWorld;
    s.priority = priority;
    s.sink = sink;
    return s;
}

void RegisterAll(TypeRegistry& types, TestSink& save, TestSink& other) {
    constexpr uint8_t both = kHostToClient | kClientToHost;
    types.Register(Spec(kSave, 1u << 20, 1u << 20, false, kHostToClient, true, true, 0, &save));
    types.Register(Spec(kPic, 256u << 10, 1u << 20, true, both, false, false, 1, &other));
    types.Register(Spec(kBigA, 12u << 20, 12u << 20, false, both, false, true, 2, &other));
    types.Register(Spec(kBigB, 12u << 20, 12u << 20, false, both, false, true, 2, &other));
    types.Register(Spec(kLow, 2u << 20, 2u << 20, false, both, false, false, 2, &other));
}

Bytes Pattern(size_t n, uint32_t seed) {
    Bytes b(n);
    uint32_t x = seed ? seed : 1u;
    for (size_t i = 0; i < n; ++i) {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        b[i] = static_cast<uint8_t>(x);
    }
    return b;
}

BulkBeginPayload MkBegin(uint32_t id, TypeId type, uint32_t total, uint32_t raw, uint8_t flags, uint32_t crc) {
    BulkBeginPayload b{};
    b.id = id;
    b.type = type;
    b.flags = flags;
    b.totalBytes = total;
    b.rawBytes = raw;
    b.crc32 = crc;
    return b;
}

// The receiver alone, with the worker driven by hand so each result lands at a fixed moment.
struct RxRig {
    TypeRegistry types;
    BulkWorker   worker;
    TestSink     save, other;
    BulkReceiver rx{types, worker};
    std::vector<std::pair<Peer, BulkEndPayload>> ends;
    std::vector<std::string> violations;
    bool     ready = true;
    uint64_t now = 1000;
    Peer     client{10, 1, true};
    Peer     host{20, 0, false};

    RxRig() {
        RegisterAll(types, save, other);
        BulkReceiver::Hooks h;
        h.violation = [this](const Peer&, Violation v, const char* what) {
            violations.push_back(std::string(v == Violation::Flood ? "flood: " : "malformed: ") + what);
        };
        h.worldReady = [this](const Peer&) { return ready; };
        h.queueEnd = [this](const Peer& p, const BulkEndPayload& e) { ends.emplace_back(p, e); };
        rx.SetHooks(std::move(h));
    }

    void Begin(const Peer& p, const BulkBeginPayload& b) { rx.OnBegin(p, reinterpret_cast<const uint8_t*>(&b), sizeof(b), now); }
    void Chunk(const Peer& p, uint32_t id, uint32_t index, const uint8_t* d, size_t n) {
        Bytes m(sizeof(BulkChunkHeader) + n);
        const BulkChunkHeader h{id, index};
        std::memcpy(m.data(), &h, sizeof(h));
        if (n) std::memcpy(m.data() + sizeof(h), d, n);
        rx.OnChunk(p, m.data(), static_cast<int>(m.size()), now);
    }
    void End(const Peer& p, uint32_t id, uint8_t whose, Reason why) {
        const BulkEndPayload e{id, whose, static_cast<uint8_t>(why), 0};
        rx.OnEnd(p, reinterpret_cast<const uint8_t*>(&e), sizeof(e), now);
    }
    // Every chunk of `wire`, in order.
    void Chunks(const Peer& p, uint32_t id, const Bytes& wire) {
        uint32_t index = 0;
        for (size_t off = 0; off < wire.size(); off += kBulkChunkBytes, ++index)
            Chunk(p, id, index, wire.data() + off, std::min<size_t>(kBulkChunkBytes, wire.size() - off));
    }
    // A whole raw stream: its Begin and its chunks.
    void Stream(const Peer& p, uint32_t id, TypeId type, const Bytes& raw) {
        const uint32_t n = static_cast<uint32_t>(raw.size());
        Begin(p, MkBegin(id, type, n, n, 0, Crc32(raw.data(), raw.size())));
        Chunks(p, id, raw);
    }
    void Settle() {
        while (worker.RunOne()) {}
        rx.Tick();
    }
    uint64_t K(const Peer& p, uint32_t id) const { return (static_cast<uint64_t>(p.connection) << 32) | id; }
    int EndsFor(uint32_t id, Reason why) const {
        int n = 0;
        for (const auto& e : ends) n += (e.second.id == id && e.second.reason == static_cast<uint8_t>(why) && e.second.whose == kWhoseReceiver) ? 1 : 0;
        return n;
    }
    int EndsOf(uint32_t id) const {
        int n = 0;
        for (const auto& e : ends) n += e.second.id == id ? 1 : 0;
        return n;
    }
};

void TestHappyPaths(Checker& check) {
    RxRig r;
    const Bytes small = Pattern(100, 7);
    r.Stream(r.client, 1, kPic, small);
    check(r.rx.Count().validating == 1 && r.worker.Pending() == 1, "a complete stream is validating with one job queued");
    r.Settle();
    check(r.other.Applies(r.K(r.client, 1)) == 1 && r.EndsFor(1, Reason::Applied) == 1, "a stream applies once and is answered applied");
    check(r.other.Seen(r.K(r.client, 1)) == std::make_pair(small.size(), Crc32(small.data(), small.size())), "the sink saw the raw bytes and their CRC");
    check(r.rx.Count().validating == 0 && r.rx.Count().receiving == 0, "an applied stream leaves no record");

    const Bytes exact = Pattern(kBulkChunkBytes, 9), over = Pattern(kBulkChunkBytes + 1, 11);
    r.Stream(r.client, 2, kPic, exact);
    r.Stream(r.client, 3, kPic, over);
    uint64_t got = 0, total = 0;
    check(!r.rx.Progress(kPic, got, total) || got == total, "progress of finished streams reads whole");
    r.Settle();
    check(r.other.Applies(r.K(r.client, 2)) == 1 && r.other.Applies(r.K(r.client, 3)) == 1, "56 KiB and 56 KiB + 1 both apply");

    // A deflated stream is inflated into exactly its raw size and judged by the CRC over the raw bytes.
    const Bytes zeros(64 * 1024, 0);
    SendJob job;
    job.raw = std::make_shared<const Bytes>(zeros);
    job.allowDeflate = true;
    const SendOutcome packed = ProcessSend(job);
    check(packed.ok && packed.deflated && packed.wire->size() < zeros.size() / 8 * 7, "64 KiB of zeros deflates under 7/8");
    r.Begin(r.client, MkBegin(4, kPic, static_cast<uint32_t>(packed.wire->size()), packed.rawBytes, kFlagDeflated, packed.crc));
    r.Chunks(r.client, 4, *packed.wire);
    r.Settle();
    check(r.other.Applies(r.K(r.client, 4)) == 1 && r.other.Seen(r.K(r.client, 4)).first == zeros.size(), "a deflated stream applies at its raw size");

    // A deflated stream that is one byte short of its raw size fails at the inflate, not at the sink.
    Bytes cut(packed.wire->begin(), packed.wire->end() - 1);
    r.Begin(r.client, MkBegin(5, kPic, static_cast<uint32_t>(cut.size()), packed.rawBytes, kFlagDeflated, packed.crc));
    r.Chunks(r.client, 5, cut);
    r.Settle();
    check(r.other.AbortedWith(r.K(r.client, 5), Reason::Inflate) && r.EndsFor(5, Reason::Inflate) == 1, "a truncated deflate ends inflate");
    // A raw size the stream does not fill is the same failure.
    r.Begin(r.client, MkBegin(6, kPic, static_cast<uint32_t>(packed.wire->size()), packed.rawBytes + 5, kFlagDeflated, packed.crc));
    r.Chunks(r.client, 6, *packed.wire);
    r.Settle();
    check(r.other.AbortedWith(r.K(r.client, 6), Reason::Inflate), "a deflate that ends short of the announced raw size ends inflate");

    Bytes bent = Pattern(1000, 3);
    r.Begin(r.client, MkBegin(7, kPic, 1000, 1000, 0, Crc32(bent.data(), bent.size()) ^ 1u));
    r.Chunks(r.client, 7, bent);
    r.Settle();
    check(r.other.AbortedWith(r.K(r.client, 7), Reason::Crc) && r.EndsFor(7, Reason::Crc) == 1, "a wrong CRC ends crc");

    r.other.validateOk = false;
    r.Stream(r.client, 8, kPic, small);
    r.Settle();
    check(r.other.AbortedWith(r.K(r.client, 8), Reason::SinkRefused) && r.other.AbortHadResult(r.K(r.client, 8)),
          "a Validate that refuses ends sink-refused and Aborted gets its product");
    r.other.validateOk = true;
    r.other.applyOk = false;
    r.Stream(r.client, 9, kPic, small);
    r.Settle();
    check(r.other.Applies(r.K(r.client, 9)) == 1 && r.other.Aborts(r.K(r.client, 9)) == 0 && r.EndsFor(9, Reason::SinkRefused) == 1,
          "an Apply that fails ends sink-refused with no Aborted after it");
    check(r.violations.empty(), "no happy path was a violation");
}

void TestRefusals(Checker& check) {
    RxRig r;
    const Bytes b100 = Pattern(100, 5);
    const uint32_t crc = Crc32(b100.data(), b100.size());
    // unknown type: no sink to tell
    r.Begin(r.client, MkBegin(1, 7, 100, 100, 0, crc));
    r.rx.Tick();
    check(r.EndsFor(1, Reason::UnknownType) == 1, "an unregistered type is refused unknown-type with one End");
    // direction: a Save from a client
    r.Begin(r.client, MkBegin(2, kSave, 100, 100, 0, crc));
    r.rx.Tick();
    check(r.EndsFor(2, Reason::Direction) == 1 && r.save.AbortedWith(r.K(r.client, 2), Reason::Direction), "a refused direction ends once, Aborted once");
    // bounds (the flag on a type that does not deflate is the fifth)
    r.Begin(r.client, MkBegin(3, kPic, 256u << 10 | 1u, 256u << 10 | 1u, 0, crc));
    r.Begin(r.client, MkBegin(4, kPic, 100, 99, 0, crc));
    r.Begin(r.client, MkBegin(5, kLow, 100, 100, kFlagDeflated, crc));
    r.Begin(r.client, MkBegin(6, kPic, 0, 0, 0, 0));
    r.Begin(r.client, MkBegin(7, kPic, 100, 2u << 20, kFlagDeflated, crc));
    r.rx.Tick();
    bool bounds = true;
    for (uint32_t id = 3; id <= 7; ++id) bounds = bounds && r.EndsFor(id, Reason::Bound) == 1 && r.other.AbortedWith(r.K(r.client, id), Reason::Bound);
    check(bounds, "each broken bound is refused bound (size, raw != total, no flag, empty, raw size)");
    // pre-world
    r.ready = false;
    r.Begin(r.client, MkBegin(8, kPic, 100, 100, 0, crc));
    r.rx.Tick();
    check(r.EndsFor(8, Reason::PreWorld) == 1, "a type that needs the world is refused before it");
    r.ready = true;
    // sink refusal at the Begin
    r.other.admit = Reason::SinkRefused;
    r.Begin(r.client, MkBegin(9, kPic, 100, 100, 0, crc));
    r.rx.Tick();
    check(r.EndsFor(9, Reason::SinkRefused) == 1 && r.other.AbortedWith(r.K(r.client, 9), Reason::SinkRefused), "a refusing AdmitBegin ends sink-refused");
    r.other.admit = kAdmitted;
    // busy: a second receiving stream of a type
    r.Begin(r.client, MkBegin(10, kPic, 200, 200, 0, 0));
    r.Begin(r.client, MkBegin(11, kPic, 100, 100, 0, crc));
    r.rx.Tick();
    check(r.EndsFor(11, Reason::Busy) == 1 && r.other.AbortedWith(r.K(r.client, 11), Reason::Busy) && r.rx.Count().receiving == 1,
          "a second receiving stream of a type is refused busy and the first stays");
    r.End(r.client, 10, kWhoseSender, Reason::Abort);
    r.rx.Tick();
    // busy: the budget (two 12 MiB streams in a 16 MiB budget)
    r.Begin(r.client, MkBegin(12, kBigA, 12u << 20, 12u << 20, 0, 0));
    r.Begin(r.client, MkBegin(13, kBigB, 12u << 20, 12u << 20, 0, 0));
    r.rx.Tick();
    check(r.EndsFor(13, Reason::Busy) == 1 && r.rx.Count().receiving == 1, "a stream past the connection's budget is refused busy");
    r.End(r.client, 12, kWhoseSender, Reason::Abort);
    r.rx.Tick();
    r.Begin(r.client, MkBegin(14, kBigB, 12u << 20, 12u << 20, 0, 0));
    r.rx.Tick();
    check(r.rx.Count().receiving == 1, "the charge of an ended stream is released once its Aborted returned");
    r.End(r.client, 14, kWhoseSender, Reason::Abort);
    r.rx.Tick();

    // every admitted-or-refused id of a registered type got exactly one terminal call, and an End when refused
    bool once = true;
    for (uint32_t id = 2; id <= 14; ++id) {
        if (id == 10 || id == 12 || id == 14) continue;  // opened, then ended by the sender's abort below
        once = once && r.save.Terminal(r.K(r.client, id)) + r.other.Terminal(r.K(r.client, id)) == 1 && r.EndsOf(id) == 1;
    }
    check(once, "one terminal call and one End for every refused Begin of a registered type");
    check(r.other.AbortedWith(r.K(r.client, 10), Reason::Abort) && r.EndsFor(10, Reason::Abort) == 1, "a sender's abort ends its receiving stream, answered abort once");
    check(r.rx.Count().receiving == 0 && r.rx.Count().outbox == 0, "the refusals left no record and no outbox");
}

void TestIdRules(Checker& check) {
    // From a client every id error ends the client and reaches no sink.
    RxRig c;
    c.Begin(c.client, MkBegin(1, kPic, 10, 10, 0, 0));
    c.Begin(c.client, MkBegin(1, kPic, 10, 10, 0, 0));  // a replay
    c.rx.Tick();
    check(c.violations.size() == 1 && c.EndsOf(1) == 0 && c.other.Admits(c.K(c.client, 1)) == 1, "a client's replayed id is a violation, no End, no sink call");
    RxRig s;
    s.Begin(s.client, MkBegin(3, kPic, 10, 10, 0, 0));  // a skip
    check(s.violations.size() == 1 && s.other.Admits(s.K(s.client, 3)) == 0, "a client's skipped id is a violation");
    RxRig b;
    BulkBeginPayload bad = MkBegin(1, kPic, 10, 10, 0, 0);
    bad.reserved = 1;
    b.Begin(b.client, bad);
    check(b.violations.size() == 1, "a client's reserved bits are a violation");

    // From the host a bad id is refused (its handle resolves), the stream is not ended by the client, and the
    // high-water only moves forward.
    RxRig h;
    h.Begin(h.host, MkBegin(1, kPic, 10, 10, 0, 0));
    h.Begin(h.host, MkBegin(5, kPic, 10, 10, 0, 0));   // ahead: refused, the high-water moves to 5
    h.Begin(h.host, MkBegin(3, kPic, 10, 10, 0, 0));   // behind: refused, nothing moves
    h.Begin(h.host, MkBegin(1, kPic, 10, 10, 0, 0));   // a replay of the live stream: refused, never names it
    h.rx.Tick();
    check(h.EndsFor(5, Reason::Malformed) == 1 && h.EndsFor(3, Reason::Malformed) == 1 && h.violations.empty(), "a host's bad ids are refused malformed and never end the client");
    check(h.other.Admits(h.K(h.host, 5)) == 0 && h.other.Admits(h.K(h.host, 3)) == 0, "a bad id reaches no sink");
    check(h.rx.Count().receiving == 1, "the live stream was untouched by the replay of its id");
    h.End(h.host, 1, kWhoseSender, Reason::Abort);
    h.rx.Tick();
    h.Begin(h.host, MkBegin(6, kPic, 10, 10, 0, 0));
    h.rx.Tick();
    check(h.other.Admits(h.K(h.host, 6)) == 1 && h.rx.Count().receiving == 1, "after a skip the next honest id continues from it");
    h.Chunk(h.host, 40, 0, nullptr, 0);
    h.rx.Tick();
    check(h.violations.empty(), "a host's chunk above the high-water is dropped, not a violation");
}

void TestChunkRules(Checker& check) {
    RxRig r;
    const Bytes data = Pattern(kBulkChunkBytes + 10, 4);
    r.Begin(r.host, MkBegin(1, kPic, static_cast<uint32_t>(data.size()), static_cast<uint32_t>(data.size()), 0, 0));
    r.Chunk(r.host, 1, 1, data.data(), 10);  // index 1 first: out of order
    r.rx.Tick();
    check(r.other.AbortedWith(r.K(r.host, 1), Reason::Malformed) && r.EndsFor(1, Reason::Malformed) == 1 && r.violations.empty(),
          "a host's out-of-order chunk ends that stream malformed and the client stays");
    r.Chunk(r.host, 1, 0, data.data(), kBulkChunkBytes);
    r.rx.Tick();
    check(r.rx.Count().stale == 1 && r.EndsOf(1) == 1, "a chunk of an ended stream is dropped and counted, with no reply");

    r.Begin(r.host, MkBegin(2, kPic, static_cast<uint32_t>(data.size()), static_cast<uint32_t>(data.size()), 0, 0));
    r.Chunk(r.host, 2, 0, data.data(), kBulkChunkBytes - 1);  // not a full chunk before the last
    r.rx.Tick();
    check(r.other.AbortedWith(r.K(r.host, 2), Reason::Malformed), "a short chunk before the last ends the stream malformed");

    RxRig c;
    c.Begin(c.client, MkBegin(1, kPic, 100, 100, 0, 0));
    c.Chunk(c.client, 1, 0, data.data(), 99);
    check(c.violations.size() == 1, "a client's wrong-length chunk is a violation");
    c.violations.clear();
    c.Chunk(c.client, 9, 0, data.data(), 1);
    check(c.violations.empty(), "after a violation the connection's later messages are ignored");

    RxRig a;
    a.Begin(a.client, MkBegin(1, kPic, 100, 100, 0, 0));
    a.Chunk(a.client, 5, 0, data.data(), 1);
    check(a.violations.size() == 1, "a client's chunk above the high-water is a violation");

    RxRig f;
    for (int i = 0; i < 40 && f.violations.empty(); ++i) f.Begin(f.client, MkBegin(static_cast<uint32_t>(i + 1), 7, 1, 1, 0, 0));
    check(f.violations.size() == 1 && f.violations[0].rfind("flood", 0) == 0, "past its message bucket a client is a flood, once");

    RxRig o;
    for (uint32_t i = 1; i <= 100; ++i) o.Begin(o.host, MkBegin(i, 7, 1, 1, 0, 0));
    check(o.rx.Count().outbox <= BulkReceiver::kOutboxLimit && o.violations.empty(), "a host's outbox is bounded by dropping its oldest Ends");

    RxRig hi;
    for (uint32_t i = 1; i <= 100; ++i) hi.End(hi.host, i, kWhoseReceiver, Reason::Applied);
    check(hi.rx.Count().inbox == BulkReceiver::kInboxLimit && hi.violations.empty(),
          "a host's Ends about our streams stop at the inbox bound, the excess dropped and the client staying");
    RxRig ci;
    for (uint32_t i = 1; i <= 100 && ci.violations.empty(); ++i) ci.End(ci.client, i, kWhoseReceiver, Reason::Applied);
    check(ci.violations.size() == 1 && ci.rx.Count().inbox <= BulkReceiver::kInboxLimit,
          "a client's flood of Ends about our streams is a violation before the inbox passes its bound");
}

void TestEndings(Checker& check) {
    const Bytes data = Pattern(300, 8);
    // a disconnect at each record state
    {
        RxRig r;
        r.Begin(r.client, MkBegin(1, kPic, 300, 300, 0, Crc32(data.data(), data.size())));
        r.Chunk(r.client, 1, 0, data.data(), 100);  // not a full chunk: malformed? the last chunk must hold the rest
        check(!r.violations.empty(), "a short only-chunk is malformed");
    }
    {
        RxRig r;
        r.Begin(r.client, MkBegin(1, kBigA, 12u << 20, 12u << 20, 0, 0));
        r.Chunk(r.client, 1, 0, Pattern(kBulkChunkBytes, 1).data(), kBulkChunkBytes);
        r.rx.OnDisconnect(r.client.connection);
        check(r.other.AbortedWith(r.K(r.client, 1), Reason::Leaving) && r.rx.Count().receiving == 0, "a disconnect ends a receiving stream Aborted(leaving)");
    }
    {
        RxRig r;
        r.Stream(r.client, 1, kPic, data);
        r.rx.OnDisconnect(r.client.connection);
        check(r.rx.Count().ending == 1 && r.other.Terminal(r.K(r.client, 1)) == 0, "a validating stream becomes ending and is not ended yet");
        r.Settle();
        check(r.other.AbortedWith(r.K(r.client, 1), Reason::Leaving) && r.other.AbortHadResult(r.K(r.client, 1)) && r.other.Applies(r.K(r.client, 1)) == 0,
              "its worker result goes to Aborted(leaving) with the result");
        check(r.rx.Count().ending == 0, "and the record is gone");
    }
    {
        RxRig r;
        r.Begin(r.client, MkBegin(1, kPic, 5, 5, 0, 0));
        r.Begin(r.client, MkBegin(2, kPic, 5, 5, 0, 0));  // refused busy: its Aborted waits in the outbox
        r.rx.OnDisconnect(r.client.connection);
        check(r.other.AbortedWith(r.K(r.client, 2), Reason::Busy) && r.other.AbortedWith(r.K(r.client, 1), Reason::Leaving), "the outbox is drained before a disconnect ends the records");
    }
    // Stop with a pending result, and with a queued job that never ran
    {
        RxRig r;
        r.Stream(r.client, 1, kPic, data);
        r.worker.RunOne();
        r.Begin(r.client, MkBegin(2, kBigA, 12u << 20, 12u << 20, 0, 0));
        r.worker.Stop();
        r.rx.EndAll();
        check(r.other.AbortedWith(r.K(r.client, 1), Reason::Leaving) && r.other.AbortHadResult(r.K(r.client, 1)), "Stop hands a finished result to Aborted(leaving)");
        check(r.other.AbortedWith(r.K(r.client, 2), Reason::Leaving) && !r.other.AbortHadResult(r.K(r.client, 2)) && r.rx.Count().receiving == 0, "Stop ends a receiving stream Aborted(leaving)");
        const Peer again{11, 2, true};  // a fresh connection: its ids count from 1
        r.Stream(again, 1, kPic, data);
        r.worker.Stop();
        r.rx.EndAll();
        check(r.other.AbortedWith(r.K(again, 1), Reason::Leaving) && !r.other.AbortHadResult(r.K(again, 1)), "Stop ends a stream whose job never ran Aborted(leaving)");
    }
    // an empty stream
    {
        RxRig r;
        r.Begin(r.host, MkBegin(1, kSave, 0, 0, 0, 0));
        check(r.rx.Count().validating == 1, "an accepted empty stream goes straight to validating");
        r.Settle();
        check(r.save.Applies(r.K(r.host, 1)) == 1 && r.EndsFor(1, Reason::Applied) == 1, "an empty stream applies and is answered applied");
        r.Begin(r.host, MkBegin(2, kSave, 0, 0, 0, 12345));
        r.Settle();
        check(r.save.AbortedWith(r.K(r.host, 2), Reason::Crc), "an empty stream with a wrong CRC ends crc");
    }
    // a world change
    {
        RxRig r;
        r.Stream(r.client, 1, kLow, data);                                // validating, not preWorld
        r.Begin(r.client, MkBegin(2, kBigA, 12u << 20, 12u << 20, 0, 0));  // receiving, preWorld
        r.Begin(r.client, MkBegin(3, kPic, 300, 300, 0, 0));               // receiving, not preWorld
        r.rx.NoteWorldChange();
        check(r.other.AbortedWith(r.K(r.client, 3), Reason::World) && r.EndsFor(3, Reason::World) == 1 && r.EndsFor(2, Reason::World) == 0 && r.rx.Count().receiving == 1,
              "a world change ends a receiving non-preWorld stream and spares a preWorld one");
        r.Settle();
        check(r.other.AbortedWith(r.K(r.client, 1), Reason::World) && r.other.AbortHadResult(r.K(r.client, 1)) && r.EndsFor(1, Reason::World) == 1,
              "a validating non-preWorld stream from before a world change ends world with its result");
        r.rx.EndAll();
    }
}

// The sender and receiver of two sides wired to each other, the worker driven by hand.
struct Side {
    TypeRegistry types;
    BulkWorker   worker;
    TestSink     save, other;
    BulkReceiver rx{types, worker};
    BulkSender   tx{types, worker};
    Peer         peer;  // the other side as this side knows it
    bool         admit = true;
    int          refused = 0;
    std::vector<std::string> violations;
    explicit Side(Peer p) : peer(p) { RegisterAll(types, save, other); }
};

struct Pair {
    Side host{Peer{1, 1, true}};
    Side client{Peer{2, 0, false}};
    std::vector<std::string> trace;  // "H:B1" a Begin id 1 from the host, "C:E1" an End for id 1 from the client...
    uint64_t now = 1000;

    Pair() {
        Wire(host, client, "H");
        Wire(client, host, "C");
    }
    // `from`'s sender delivers into `to`'s receiver, as the peer `to` knows `from` by.
    void Wire(Side& from, Side& to, const char* tag) {
        const Peer fromAsSeenByTo = to.peer;
        BulkSender::Hooks sh;
        sh.peerOf = [&from](int) { return from.peer; };
        sh.worldReady = [](const Peer&) { return true; };
        sh.readyPeers = [&from](std::vector<Peer>& out) { out.push_back(from.peer); };
        sh.violation = [&from](const Peer&, Violation, const char* what) { from.violations.push_back(what); };
        sh.send = [this, &from, &to, tag, fromAsSeenByTo](const Peer&, WireKind kind, const void* p, int len) {
            if (!from.admit) {
                ++from.refused;
                return false;
            }
            const uint8_t* d = static_cast<const uint8_t*>(p);
            uint32_t id = 0;
            std::memcpy(&id, d, 4);
            const char* k = kind == WireKind::Begin ? "B" : kind == WireKind::Chunk ? "C" : "E";
            if (kind != WireKind::Chunk) trace.push_back(std::string(tag) + ":" + k + std::to_string(id));
            if (kind == WireKind::Begin) to.rx.OnBegin(fromAsSeenByTo, d, len, now);
            else if (kind == WireKind::Chunk) to.rx.OnChunk(fromAsSeenByTo, d, len, now);
            else to.rx.OnEnd(fromAsSeenByTo, d, len, now);
            return true;
        };
        from.tx.SetHooks(std::move(sh));
        BulkReceiver::Hooks rh;
        rh.violation = [&to](const Peer&, Violation, const char* what) { to.violations.push_back(what); };
        rh.worldReady = [](const Peer&) { return true; };
        rh.queueEnd = [&to](const Peer& p, const BulkEndPayload& e) { to.tx.QueueEnd(p, e); };
        rh.inboundEnd = [&to](const Peer& p, const BulkEndPayload& e) { to.tx.OnInboundEnd(p, e); };
        to.rx.SetHooks(std::move(rh));
    }
    // One round: every worker job, both senders' pumps, both receivers' ticks.
    void Round() {
        now += 16;
        while (host.worker.RunOne()) {}
        while (client.worker.RunOne()) {}
        host.tx.Tick(now);
        client.tx.Tick(now);
        host.rx.Tick();
        client.rx.Tick();
    }
    template <class Pred>
    bool Until(Pred done, int rounds = 400) {
        for (int i = 0; i < rounds && !done(); ++i) Round();
        return done();
    }
    int TraceAt(const std::string& s) const {
        for (size_t i = 0; i < trace.size(); ++i)
            if (trace[i] == s) return static_cast<int>(i);
        return -1;
    }
};

BytesPtr Share(Bytes b) { return std::make_shared<const Bytes>(std::move(b)); }

void TestRoundtrips(Checker& check) {
    Pair p;
    // sizes both ways; the receiver's apply sees what the sender CRC'd
    const size_t sizes[] = {1, kBulkChunkBytes, kBulkChunkBytes + 1, 200 * 1024};
    uint32_t hostIds = 0, clientIds = 0;
    bool allDone = true, allSame = true;
    for (size_t n : sizes) {
        const Bytes data = Pattern(n, static_cast<uint32_t>(n));
        const uint32_t crc = Crc32(data.data(), data.size());
        Handle toClient = p.host.tx.Send(1, kPic, nullptr, Share(data), {});
        Handle toHost = p.client.tx.Send(0, kPic, nullptr, Share(data), {});
        allDone = allDone && p.Until([&] { return p.host.tx.Status(toClient).state == SendState::Done && p.client.tx.Status(toHost).state == SendState::Done; });
        ++hostIds;
        ++clientIds;
        allSame = allSame && p.client.other.Seen((2ull << 32) | hostIds) == std::make_pair(n, crc) && p.host.other.Seen((1ull << 32) | clientIds) == std::make_pair(n, crc);
    }
    check(allDone, "streams of 1 B, 56 KiB, 56 KiB + 1 and 300 KiB reach done both ways");
    check(allSame, "each apply names the sender's size and CRC");
    check(p.host.violations.empty() && p.client.violations.empty(), "the roundtrips raised no violation");

    // deflate: 1 MiB of zeros crosses in far fewer bytes
    Handle z = p.host.tx.Send(1, kPic, nullptr, Share(Bytes(1u << 20, 0)), {});
    check(p.Until([&] { return p.host.tx.Status(z).state == SendState::Done; }) && p.host.tx.Status(z).totalBytes < (1u << 20) / 8 * 7,
          "a compressible stream crosses deflated and is applied at its raw size");

    // one outstanding per (connection, type): the second Begin goes only after the first's End came back
    p.trace.clear();
    Handle a = p.host.tx.Send(1, kPic, nullptr, Share(Pattern(200 * 1024, 1)), {});
    Handle b = p.host.tx.Send(1, kPic, nullptr, Share(Pattern(100, 2)), {});
    p.Until([&] { return p.host.tx.Status(b).state == SendState::Done; });
    const int endOfFirst = p.TraceAt("C:E" + std::to_string(p.host.tx.Status(a).id));
    const int beginOfSecond = p.TraceAt("H:B" + std::to_string(p.host.tx.Status(b).id));
    check(p.host.tx.Status(a).state == SendState::Done && endOfFirst >= 0 && beginOfSecond > endOfFirst, "the next stream of a type begins only after the previous one's End");

    // priority: a higher class's Begin goes before a lower stream's last chunk
    p.trace.clear();
    SendOptions low;
    Handle lo = p.host.tx.Send(1, kLow, nullptr, Share(Pattern(1u << 20, 3)), low);
    p.Round();
    p.Round();
    Handle hi = p.host.tx.Send(1, kPic, nullptr, Share(Pattern(1000, 4)), {});
    p.Until([&] { return p.host.tx.Status(lo).state == SendState::Done && p.host.tx.Status(hi).state == SendState::Done; });
    const int hiBegin = p.TraceAt("H:B" + std::to_string(p.host.tx.Status(hi).id));
    const int loEnd = p.TraceAt("C:E" + std::to_string(p.host.tx.Status(lo).id));
    check(hiBegin >= 0 && loEnd > hiBegin && p.host.tx.Status(lo).state == SendState::Done, "a higher class begins before a lower stream finishes, and both complete");

    // admission refused: nothing is sent, the id is not taken, the same Begin goes when admission opens
    p.host.admit = false;
    Handle held = p.host.tx.Send(1, kPic, nullptr, Share(Pattern(50, 5)), {});
    p.Round();
    p.Round();
    check(p.host.refused > 0 && p.host.tx.Status(held).id == 0, "a refused send takes no id");
    p.host.admit = true;
    p.Until([&] { return p.host.tx.Status(held).state == SendState::Done; });
    check(p.host.tx.Status(held).state == SendState::Done && p.host.tx.Status(held).id == p.host.tx.Status(hi).id + 1, "the held stream's id continues the counter");
}

void TestSenderRules(Checker& check) {
    Pair p;
    SendStatus st;
    // local refusals
    st = p.host.tx.Status(p.host.tx.Send(1, 7, nullptr, Share(Pattern(5, 1)), {}));
    check(st.state == SendState::Refused && st.reason == Reason::UnknownType, "an unregistered type is refused locally");
    st = p.client.tx.Status(p.client.tx.Send(0, kSave, nullptr, Share(Pattern(5, 1)), {}));
    check(st.state == SendState::Refused && st.reason == Reason::Direction, "a type sent against its direction is refused locally");
    st = p.host.tx.Status(p.host.tx.Send(1, kPic, nullptr, Share(Pattern((1u << 20) + 1, 1)), {}));
    check(st.state == SendState::Refused && st.reason == Reason::Bound, "past the raw bound is refused locally");
    st = p.host.tx.Status(p.host.tx.Send(1, kPic, nullptr, Share(Bytes()), {}));
    check(st.state == SendState::Refused && st.reason == Reason::Bound, "an empty stream of a type that forbids it is refused locally");
    int fired = 0;
    SendOptions cb;
    cb.onEnd = [&](Handle, const SendStatus&) { ++fired; };
    p.host.tx.Send(1, 7, nullptr, Share(Pattern(5, 1)), cb);
    check(fired == 0, "a local refusal's callback does not run inside Send");
    p.Round();
    check(fired == 1, "and runs at the next tick, once");

    // an empty Save crosses; a cancel before the Begin sends nothing; a cancel after it sends the sender's End
    Handle empty = p.host.tx.Send(1, kSave, nullptr, Share(Bytes()), {});
    check(p.Until([&] { return p.host.tx.Status(empty).state == SendState::Done; }), "an empty stream of a type that allows it reaches done");
    p.host.admit = false;
    Handle early = p.host.tx.Send(1, kPic, nullptr, Share(Pattern(100, 1)), {});
    check(p.host.tx.Cancel(early) && p.host.tx.Status(early).state == SendState::Cancelled, "an unstarted stream cancels at once");
    p.host.admit = true;
    p.trace.clear();
    p.Round();
    check(p.trace.empty(), "a cancelled unstarted stream put nothing on the wire");

    Handle big = p.host.tx.Send(1, kPic, nullptr, Share(Pattern(256 * 1024, 9)), {});
    p.Until([&] { return p.host.tx.Status(big).state == SendState::Sending; });
    const uint32_t bigId = p.host.tx.Status(big).id;
    check(p.host.tx.Cancel(big), "a started stream cancels");
    Handle next = p.host.tx.Send(1, kPic, nullptr, Share(Pattern(80, 3)), {});
    check(p.Until([&] { return p.host.tx.Status(next).state == SendState::Done; }), "the next stream of the type lands after a cancel");
    check(p.client.other.AbortedWith((2ull << 32) | bigId, Reason::Abort) && p.client.other.Applies((2ull << 32) | bigId) == 0, "the receiver ended the cancelled stream once, Aborted(abort)");
    check(p.TraceAt("H:E" + std::to_string(bigId)) >= 0 && p.TraceAt("H:B" + std::to_string(p.host.tx.Status(next).id)) > p.TraceAt("C:E" + std::to_string(bigId)),
          "the sender's End followed its chunks and the next Begin waited for the receiver's answer");

    // the queue: the oldest unstarted past 8 is refused, and a coalesce key replaces a queued stream
    Pair q;
    q.host.admit = false;
    std::vector<Handle> hs;
    for (int i = 0; i < 10; ++i) hs.push_back(q.host.tx.Send(1, kPic, nullptr, Share(Pattern(10, static_cast<uint32_t>(i + 1))), {}));
    check(q.host.tx.Status(hs[0]).state == SendState::Refused && q.host.tx.Status(hs[1]).state == SendState::Refused && q.host.tx.Status(hs[2]).state == SendState::Queued,
          "past 8 queued the oldest unstarted are refused locally");
    SendOptions key;
    key.coalesceKey = 77;
    Handle k1 = q.host.tx.Send(1, kLow, nullptr, Share(Pattern(10, 1)), key);
    Handle k2 = q.host.tx.Send(1, kLow, nullptr, Share(Pattern(10, 2)), key);
    check(q.host.tx.Status(k1).state == SendState::Cancelled && q.host.tx.Status(k2).state == SendState::Queued, "a newer stream with the same key replaces the queued one");

    // a disconnect cancels a started stream and drops the queue
    Pair d;
    Handle run = d.host.tx.Send(1, kPic, nullptr, Share(Pattern(256 * 1024, 1)), {});
    Handle waiting = d.host.tx.Send(1, kPic, nullptr, Share(Pattern(10, 2)), {});
    d.Until([&] { return d.host.tx.Status(run).state == SendState::Sending; });
    d.host.tx.OnDisconnect(1);
    d.client.rx.OnDisconnect(2);
    check(d.client.other.AbortedWith((2ull << 32) | d.host.tx.Status(run).id, Reason::Leaving), "the receiver ended its half of the stream Aborted(leaving)");
    check(d.host.tx.Status(run).state == SendState::Cancelled && d.host.tx.Status(run).reason == Reason::Leaving && d.host.tx.Status(waiting).state == SendState::Cancelled,
          "a disconnect cancels the started and the queued streams, leaving");
    check(d.host.tx.LiveStreams() == 0, "and leaves none live");
}

void TestMisbehaviour(Checker& check) {
    // a host's skipped id: the client logs it and stays, the host's handle resolves malformed, the next stream lands
    {
        Pair p;
        p.host.tx.SetMisbehave(true);
        SendOptions skip;
        skip.skipIdOnce = true;
        Handle bad = p.host.tx.Send(1, kPic, nullptr, Share(Pattern(100, 1)), skip);
        p.Until([&] { return p.host.tx.Status(bad).state == SendState::Refused; });
        check(p.host.tx.Status(bad).state == SendState::Refused && p.host.tx.Status(bad).reason == Reason::Malformed && p.client.violations.empty(),
              "a host's skipped id ends its handle malformed and not the client");
        Handle good = p.host.tx.Send(1, kPic, nullptr, Share(Pattern(1, 2)), {});
        check(p.Until([&] { return p.host.tx.Status(good).state == SendState::Done; }), "the next stream from that host lands");
    }
    // a client's skipped id ends the client
    {
        Pair p;
        p.client.tx.SetMisbehave(true);
        SendOptions skip;
        skip.skipIdOnce = true;
        p.client.tx.Send(0, kPic, nullptr, Share(Pattern(100, 1)), skip);
        p.Until([&] { return !p.host.violations.empty(); });
        check(p.host.violations.size() == 1, "a client's skipped id is reported for the host to end it");
    }
    // a client's End for no stream, and an applied before the last chunk, are reported by the sender
    {
        Pair p;
        p.client.tx.OnInboundEnd(Peer{2, 0, false}, BulkEndPayload{9, kWhoseReceiver, 0, 0});
        check(p.host.violations.empty() && p.client.violations.empty(), "a host's End for no stream is ignored");
        p.host.tx.OnInboundEnd(Peer{1, 1, true}, BulkEndPayload{9, kWhoseReceiver, 0, 0});
        check(p.host.violations.size() == 1, "a client's End for no stream is reported");
    }
}

// The same roundtrip with the worker on its own thread: the stop order and the result handoff across threads.
void TestThreaded(Checker& check) {
    Pair p;
    check(p.host.worker.Start() && p.client.worker.Start(), "both workers start");
    const Bytes data = Pattern(200 * 1024, 21);
    Handle h = p.host.tx.Send(1, kPic, nullptr, Share(data), {});
    bool done = false;
    for (int i = 0; i < 2'000'000 && !done; ++i) {
        p.now += 16;
        p.host.tx.Tick(p.now);
        p.client.tx.Tick(p.now);
        p.host.rx.Tick();
        p.client.rx.Tick();
        done = p.host.tx.Status(h).state == SendState::Done;
        if (!done) std::this_thread::yield();
    }
    check(done && p.client.other.Applies((2ull << 32) | p.host.tx.Status(h).id) == 1, "a stream crosses with the worker threads running");
    Handle pending = p.host.tx.Send(1, kPic, nullptr, Share(data), {});
    p.host.tx.Tick(p.now);
    p.host.worker.Stop();
    p.client.worker.Stop();
    p.host.tx.EndAll();
    p.client.rx.EndAll();
    check(p.host.tx.Status(pending).state == SendState::Cancelled && p.host.tx.Status(pending).reason == Reason::Leaving,
          "Stop cancels a stream the worker had not finished");
}

}  // namespace

bool RunSelftest() {
    Checker check;
    TestHappyPaths(check);
    TestRefusals(check);
    TestIdRules(check);
    TestChunkRules(check);
    TestEndings(check);
    TestRoundtrips(check);
    TestSenderRules(check);
    TestMisbehaviour(check);
    TestThreaded(check);
    if (check.pass == check.total) {
        UE_LOGI("bulk selftest: ALL PASS (%d checks)", check.total);
        return true;
    }
    UE_LOGE("bulk selftest: %d/%d checks passed", check.pass, check.total);
    return false;
}

}  // namespace coop::net::bulk
