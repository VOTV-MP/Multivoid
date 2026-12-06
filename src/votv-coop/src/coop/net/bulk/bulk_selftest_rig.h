// coop/net/bulk/bulk_selftest_rig.h -- the instruments of the bulk transfer's boot selftest, shared by its two files
// (bulk_selftest.cpp: the receiver; bulk_selftest_send.cpp: the sender and the two sides wired together): a checker, a
// sink that counts every call, the registered test types, a receiver alone with its worker driven by hand, and the two
// sides of a connection wired to each other in memory. Internal to those two files.

#pragma once

#include "coop/net/bulk/bulk_receive.h"
#include "coop/net/bulk/bulk_send.h"
#include "coop/net/bulk/bulk_worker.h"
#include "coop/net/crc32.h"
#include "ue_wrap/core/log.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace coop::net::bulk {

// The selftest's one reach into the worker: the start-failure state, which no honest run produces.
struct SelftestAccess {
    static void FailWorker(BulkWorker& w) { w.startFailed_.store(true); }
};

}  // namespace coop::net::bulk

namespace coop::net::bulk::selftest {

inline constexpr TypeId kSave = 0;  // host to client, preWorld, may be empty, no deflate
inline constexpr TypeId kPic = 1;    // both ways, deflates, needs the world
inline constexpr TypeId kBigA = 2;   // two types that each fit the client budget alone and not together
inline constexpr TypeId kBigB = 3;
inline constexpr TypeId kLow = 4;    // priority 2

struct Checker {
    int pass = 0;
    int total = 0;
    void operator()(bool ok, const char* what) {
        ++total;
        if (ok) {
            ++pass;
            return;
        }
        ue_wrap::log::WriteUncaptured(ue_wrap::log::Level::Error, "bulk selftest FAIL: %s", what);
    }
};

inline uint64_t KeyOf(const StreamRef& r) { return (static_cast<uint64_t>(r.connection) << 32) | r.id; }

// A sink that counts every call per stream and can be told to refuse each step. Its accessors never add a key: the
// end-of-scenario check reads the keys the sink was really called for.
class TestSink : public Sink {
public:
    Reason admit = kAdmitted;
    bool   validateOk = true;
    bool   applyOk = true;
    bool   applyThrows = false;  // Apply throws before it counts the call: the stream then ends in Aborted alone

    Reason AdmitBegin(const StreamRef& r) override {
        std::lock_guard<std::mutex> lk(mu_);
        ++admits_[KeyOf(r)];
        announced_[KeyOf(r)] = {r.totalBytes, r.rawBytes};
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
        if (applyThrows) throw std::runtime_error("selftest: the sink's Apply throws");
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
    int Admits(uint64_t k) { return Count_(admits_, k); }
    int Applies(uint64_t k) { return Count_(applies_, k); }
    int Aborts(uint64_t k) { return Count_(aborts_, k); }
    int Terminal(uint64_t k) { return Applies(k) + Aborts(k); }
    bool AbortedWith(uint64_t k, Reason why) {
        std::lock_guard<std::mutex> lk(mu_);
        auto a = aborts_.find(k);
        return a != aborts_.end() && a->second == 1 && why_[k] == why;
    }
    bool AbortHadResult(uint64_t k) {
        std::lock_guard<std::mutex> lk(mu_);
        auto h = hadResult_.find(k);
        return h != hadResult_.end() && h->second;
    }
    Reason AbortReason(uint64_t k) {
        std::lock_guard<std::mutex> lk(mu_);
        auto w = why_.find(k);
        return w == why_.end() ? Reason::Applied : w->second;
    }
    // The sizes AdmitBegin was handed for the stream (the Begin's totalBytes and rawBytes); {0, 0} when it never ran.
    std::pair<uint32_t, uint32_t> Announced(uint64_t k) {
        std::lock_guard<std::mutex> lk(mu_);
        auto a = announced_.find(k);
        return a == announced_.end() ? std::pair<uint32_t, uint32_t>{0, 0} : a->second;
    }
    std::pair<size_t, uint32_t> Seen(uint64_t k) {
        std::lock_guard<std::mutex> lk(mu_);
        auto s = sizes_.find(k);
        return s == sizes_.end() ? std::pair<size_t, uint32_t>{0, 0} : s->second;
    }
    // Every stream this sink was called for in any way.
    std::set<uint64_t> Keys() {
        std::lock_guard<std::mutex> lk(mu_);
        std::set<uint64_t> keys;
        for (const auto& kv : admits_) keys.insert(kv.first);
        for (const auto& kv : applies_) keys.insert(kv.first);
        for (const auto& kv : aborts_) keys.insert(kv.first);
        return keys;
    }

private:
    int Count_(const std::map<uint64_t, int>& m, uint64_t k) {
        std::lock_guard<std::mutex> lk(mu_);
        auto it = m.find(k);
        return it == m.end() ? 0 : it->second;
    }
    std::mutex mu_;
    std::map<uint64_t, int> admits_, applies_, aborts_;
    std::map<uint64_t, Reason> why_;
    std::map<uint64_t, bool> hadResult_;
    std::map<uint64_t, std::pair<size_t, uint32_t>> sizes_;
    std::map<uint64_t, std::pair<uint32_t, uint32_t>> announced_;
};

inline TypeSpec Spec(TypeId type, uint32_t maxBytes, uint32_t maxRaw, bool deflate, uint8_t dirs, bool empty,
                     bool preWorld, uint8_t priority, Sink* sink) {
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

inline void RegisterAll(TypeRegistry& types, TestSink& save, TestSink& other) {
    constexpr uint8_t both = kHostToClient | kClientToHost;
    types.Register(Spec(kSave, 1u << 20, 1u << 20, false, kHostToClient, true, true, 0, &save));
    types.Register(Spec(kPic, 256u << 10, 1u << 20, true, both, false, false, 1, &other));
    types.Register(Spec(kBigA, 12u << 20, 12u << 20, false, both, false, true, 2, &other));
    types.Register(Spec(kBigB, 12u << 20, 12u << 20, false, both, false, true, 2, &other));
    types.Register(Spec(kLow, 2u << 20, 2u << 20, false, both, false, false, 2, &other));
}

inline Bytes Pattern(size_t n, uint32_t seed) {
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

inline BulkBeginPayload MkBegin(uint32_t id, TypeId type, uint32_t total, uint32_t raw, uint8_t flags, uint32_t crc) {
    BulkBeginPayload b{};
    b.id = id;
    b.type = type;
    b.flags = flags;
    b.totalBytes = total;
    b.rawBytes = raw;
    b.crc32 = crc;
    return b;
}

inline BytesPtr Share(Bytes b) { return std::make_shared<const Bytes>(std::move(b)); }

using EndLog = std::vector<std::pair<Peer, BulkEndPayload>>;

// The receiver alone, with the worker driven by hand so each result lands at a fixed moment.
struct RxRig {
    TypeRegistry types;
    BulkWorker   worker;
    TestSink     save, other;
    BulkReceiver rx{types, worker};
    EndLog ends;
    std::vector<std::string> violations;
    bool     ready = true;
    bool     endsOpen = true;  // the sender's queue takes the End (false: it is full)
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
        h.queueEnd = [this](const Peer& p, const BulkEndPayload& e) {
            if (!endsOpen) return false;
            ends.emplace_back(p, e);
            return true;
        };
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

// The sender and receiver of one side, wired to the other side's in memory, the worker driven by hand.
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
        rh.queueEnd = [&to](const Peer& p, const BulkEndPayload& e) { return to.tx.QueueEnd(p, e); };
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

// The global exactly-once check: every stream `sink` was called for ended in exactly one of Apply and Aborted, and,
// when `ends` is given, the sender was sent the one End that ending owes (none when it ended leaving: its connection
// is gone). Called at the end of a scenario, after its streams have settled.
void AuditSink(Checker& check, TestSink& sink, const EndLog* ends, const char* label);

// The sender's and the wired sides' scenarios (bulk_selftest_send.cpp), run by RunSelftest.
void TestRoundtrips(Checker& check);
void TestSenderRules(Checker& check);
void TestSenderFaults(Checker& check);
void TestMisbehaviour(Checker& check);
void TestThreaded(Checker& check);
void TestCoalesce(Checker& check);
// The encode job's scenario (bulk_selftest_encode.cpp).
void TestEncode(Checker& check);

}  // namespace coop::net::bulk::selftest
