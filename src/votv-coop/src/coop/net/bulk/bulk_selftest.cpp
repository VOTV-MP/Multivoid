// coop/net/bulk/bulk_selftest.cpp -- the un-gated selftest of the bulk transfer, run once per process (shape:
// coop/atomic_file/atomic_file_selftest.cpp). No honest run refuses a Begin, replays an id, loses a connection
// mid-stream or stops with a result pending, so the receiver's record machine is driven through those events here on
// pinned sequences, with a sink that counts every call, and the sender and receiver are wired to each other in memory
// for the roundtrips (bulk_selftest_send.cpp). The invariant checked at the end of every scenario (AuditSink): each
// Begin that passed the id check and named a registered type got exactly one Apply or Aborted (a direction refusal and a
// host Begin dropped at a full outbox reach no sink: bulk_types.h), and the sender was sent
// the End its stream is owed.

#include "coop/net/bulk/bulk_selftest.h"

#include "bulk_selftest_rig.h"  // co-located: the instruments
#include "coop/net/bulk/bulk_log.h"  // SetLogSink: the scenarios' own lines are muted
#include "coop/net/bulk/picture_type.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>

namespace coop::net::bulk {
namespace selftest {

void AuditSink(Checker& check, TestSink& sink, const EndLog* ends, const char* label) {
    bool once = true, owedEnds = true;
    for (const uint64_t k : sink.Keys()) {
        once = once && sink.Applies(k) + sink.Aborts(k) == 1;
        if (!ends) continue;
        const uint32_t connection = static_cast<uint32_t>(k >> 32), id = static_cast<uint32_t>(k);
        int sent = 0;
        for (const auto& e : *ends)
            sent += (e.first.connection == connection && e.second.id == id && e.second.whose == kWhoseReceiver) ? 1 : 0;
        const bool leaving = sink.Aborts(k) == 1 && sink.AbortReason(k) == Reason::Leaving;
        owedEnds = owedEnds && sent == (leaving ? 0 : 1);
    }
    const std::string once_what = std::string(label) + ": every stream the sink saw ends in exactly one Apply or Aborted";
    check(once, once_what.c_str());
    if (ends) {
        const std::string ends_what = std::string(label) + ": each ending that is not leaving sent its stream's one End";
        check(owedEnds, ends_what.c_str());
    }
}

namespace {

// The scenarios refuse, replay and abort on purpose, and the module says so on every one: those lines are held by a
// LogCapture and never reach the process log, unless their scenario fails, which prints the last of them. Only the
// selftest's own verdict lines (printed directly) reach the log otherwise.
void Scenario(LogCapture& held, Checker& check, const char* name, void (*run)(Checker&)) {
    held.Clear();
    const int failedBefore = check.total - check.pass;
    run(check);
    if (check.total - check.pass != failedBefore) held.PrintHeld(name);
}

// The same for a scenario that reads the held lines.
void Scenario(LogCapture& held, Checker& check, const char* name, void (*run)(Checker&, LogCapture&)) {
    held.Clear();
    const int failedBefore = check.total - check.pass;
    run(check, held);
    if (check.total - check.pass != failedBefore) held.PrintHeld(name);
}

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
    r.other.applyOk = true;

    // The two exactness halves of the inflate: input left over after the stream's end, and output past the announced size.
    Bytes trailing(*packed.wire);
    trailing.push_back(0x5A);
    trailing.push_back(0xA5);
    r.Begin(r.client, MkBegin(10, kPic, static_cast<uint32_t>(trailing.size()), packed.rawBytes, kFlagDeflated, packed.crc));
    r.Chunks(r.client, 10, trailing);
    r.Settle();
    check(r.other.AbortedWith(r.K(r.client, 10), Reason::Inflate) && r.EndsFor(10, Reason::Inflate) == 1,
          "a deflate with input left over after its end ends inflate");
    r.Begin(r.client, MkBegin(11, kPic, static_cast<uint32_t>(packed.wire->size()), packed.rawBytes - 5, kFlagDeflated, packed.crc));
    r.Chunks(r.client, 11, *packed.wire);
    r.Settle();
    check(r.other.AbortedWith(r.K(r.client, 11), Reason::Inflate) && r.EndsFor(11, Reason::Inflate) == 1,
          "a deflate that produces more than the announced raw size ends inflate");

    check(r.violations.empty(), "no happy path was a violation");
    AuditSink(check, r.other, &r.ends, "happy paths");
}

void TestRefusals(Checker& check) {
    RxRig r;
    const Bytes b100 = Pattern(100, 5);
    const uint32_t crc = Crc32(b100.data(), b100.size());
    // unknown type: no sink to tell
    r.Begin(r.client, MkBegin(1, 7, 100, 100, 0, crc));
    r.rx.Tick();
    check(r.EndsFor(1, Reason::UnknownType) == 1, "an unregistered type is refused unknown-type with one End");
    // direction: a Save from a client is no stream of the type: the typed End, and the sink is never called
    r.Begin(r.client, MkBegin(2, kSave, 100, 100, 0, crc));
    r.rx.Tick();
    check(r.EndsFor(2, Reason::Direction) == 1 && r.save.Keys().empty(), "a refused direction is answered once and reaches no sink");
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
        if (id == 2 || id == 10 || id == 12 || id == 14) continue;  // refused for direction (no sink), or opened, then ended below
        once = once && r.save.Terminal(r.K(r.client, id)) + r.other.Terminal(r.K(r.client, id)) == 1 && r.EndsOf(id) == 1;
    }
    check(once && r.EndsOf(2) == 1, "one terminal call and one End for every refused Begin of a registered type");
    check(r.other.AbortedWith(r.K(r.client, 10), Reason::Abort) && r.EndsFor(10, Reason::Abort) == 1, "a sender's abort ends its receiving stream, answered abort once");
    check(r.rx.Count().receiving == 0 && r.rx.Count().outbox == 0, "the refusals left no record and no outbox");
    AuditSink(check, r.other, &r.ends, "refusals");
    AuditSink(check, r.save, &r.ends, "refusals (save)");

    // A worker that never started leaves every stream validating forever: every Begin is refused busy instead.
    RxRig w;
    SelftestAccess::FailWorker(w.worker);
    w.Begin(w.client, MkBegin(1, kPic, 5, 5, 0, 0));
    w.rx.Tick();
    check(w.EndsFor(1, Reason::Busy) == 1 && w.other.AbortedWith(w.K(w.client, 1), Reason::Busy) && w.rx.Count().receiving == 0,
          "with no worker every Begin is refused busy, Aborted once");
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

    // From the host a bad id ahead of the high-water is refused (its handle resolves) and moves it forward; one at or
    // behind it names a stream already answered or still live, so it is dropped with no End, and nothing moves. The
    // stream is not ended by the client.
    RxRig h;
    h.Begin(h.host, MkBegin(1, kPic, 10, 10, 0, 0));
    h.Begin(h.host, MkBegin(5, kPic, 10, 10, 0, 0));   // ahead: refused, the high-water moves to 5
    h.Begin(h.host, MkBegin(3, kPic, 10, 10, 0, 0));   // behind: dropped, nothing moves
    h.Begin(h.host, MkBegin(1, kPic, 10, 10, 0, 0));   // a replay of the live stream: dropped, never names it
    h.rx.Tick();
    check(h.EndsFor(5, Reason::Malformed) == 1 && h.violations.empty(), "a host's skipped id is refused malformed and never ends the client");
    check(h.EndsOf(3) == 0 && h.EndsOf(1) == 0, "a host's replayed or behind id gets no End, so it can never name the live stream");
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
    h.rx.EndAll();
    AuditSink(check, h.other, &h.ends, "id rules");

    RxRig rb;
    BulkBeginPayload reserved = MkBegin(1, kPic, 10, 10, 0, 0);
    reserved.reserved = 1;
    rb.Begin(rb.host, reserved);
    rb.Begin(rb.host, MkBegin(2, kPic, 10, 10, 0, 0));
    rb.rx.Tick();
    check(rb.EndsFor(1, Reason::Malformed) == 1 && rb.violations.empty() && rb.other.Admits(rb.K(rb.host, 2)) == 1,
          "a host's reserved bits are refused malformed, the high-water moves past it and the next id is honest");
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
    AuditSink(check, r.other, &r.ends, "chunk rules");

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
    // a malformed chunk on a stream that is not yet complete
    {
        RxRig r;
        r.Begin(r.client, MkBegin(1, kPic, 300, 300, 0, Crc32(data.data(), data.size())));
        r.Chunk(r.client, 1, 0, data.data(), 100);  // the one chunk must hold all 300 bytes
        check(!r.violations.empty(), "a short only-chunk is malformed");
    }
    // a disconnect at each record state: receiving
    {
        RxRig r;
        r.Begin(r.client, MkBegin(1, kBigA, 12u << 20, 12u << 20, 0, 0));
        r.Chunk(r.client, 1, 0, Pattern(kBulkChunkBytes, 1).data(), kBulkChunkBytes);
        r.rx.OnDisconnect(r.client.connection);
        check(r.other.AbortedWith(r.K(r.client, 1), Reason::Leaving) && r.rx.Count().receiving == 0, "a disconnect ends a receiving stream Aborted(leaving)");
        AuditSink(check, r.other, &r.ends, "disconnect while receiving");
    }
    // validating
    {
        RxRig r;
        r.Stream(r.client, 1, kPic, data);
        r.rx.OnDisconnect(r.client.connection);
        check(r.rx.Count().ending == 1 && r.other.Terminal(r.K(r.client, 1)) == 0, "a validating stream becomes ending and is not ended yet");
        r.Begin(r.client, MkBegin(2, kPic, 5, 5, 0, 0));
        check(r.other.Admits(r.K(r.client, 2)) == 0 && r.violations.empty() && r.rx.Count().receiving == 0,
              "a message on the closed handle is a dead handle, dropped before any record");
        r.Settle();
        check(r.other.AbortedWith(r.K(r.client, 1), Reason::Leaving) && r.other.AbortHadResult(r.K(r.client, 1)) && r.other.Applies(r.K(r.client, 1)) == 0,
              "its worker result goes to Aborted(leaving) with the result");
        check(r.rx.Count().ending == 0, "and the record is gone");
        AuditSink(check, r.other, &r.ends, "disconnect while validating");
    }
    // the outbox
    {
        RxRig r;
        r.Begin(r.client, MkBegin(1, kPic, 5, 5, 0, 0));
        r.Begin(r.client, MkBegin(2, kPic, 5, 5, 0, 0));  // refused busy: its Aborted waits in the outbox
        r.rx.OnDisconnect(r.client.connection);
        check(r.other.AbortedWith(r.K(r.client, 2), Reason::Busy) && r.other.AbortedWith(r.K(r.client, 1), Reason::Leaving), "the outbox is drained with the disconnect, before the records end");
        check(r.EndsFor(2, Reason::Busy) == 1, "and the End the refused Begin is owed still goes out");
        AuditSink(check, r.other, &r.ends, "disconnect with an outbox");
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
        AuditSink(check, r.other, &r.ends, "stop");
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
        AuditSink(check, r.save, &r.ends, "empty streams");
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
        AuditSink(check, r.other, &r.ends, "world change");
    }
    // an End the sender's queue refuses stays in the outbox and goes out when the queue has room
    {
        RxRig r;
        r.endsOpen = false;
        r.Begin(r.client, MkBegin(1, 7, 1, 1, 0, 0));
        r.rx.Tick();
        r.rx.Tick();
        check(r.ends.empty() && r.rx.Count().outbox == 1 && !r.rx.Idle(), "an End the sender's queue refuses is kept, and the receiver keeps ticking");
        r.endsOpen = true;
        r.rx.Tick();
        check(r.EndsFor(1, Reason::UnknownType) == 1 && r.rx.Count().outbox == 0, "and it goes out once, when the queue has room");
    }
    // a stop reaches the job between its steps; a big buffer is freed by the worker
    {
        RxRig r;
        std::atomic<bool> stopping{true};
        ReceiveJob job;
        job.spec = r.types.Find(kPic);
        job.rawBytes = static_cast<uint32_t>(data.size());
        job.crc = Crc32(data.data(), data.size());
        job.bytes = data;
        const ReceiveOutcome out = ProcessReceive(job, &stopping);
        check(out.reason == Reason::Leaving && r.other.Seen(0).first == 0, "a stopping worker ends the job before the sink's Validate");
        BulkWorker w;
        Bytes beforeStart(BulkWorker::kDiscardMinBytes);
        w.Discard(std::move(beforeStart));
        check(!beforeStart.empty(), "a buffer is not taken by a worker that is not running");
        w.Start();
        Bytes big(BulkWorker::kDiscardMinBytes), small(100);
        w.Discard(std::move(big));
        w.Discard(std::move(small));
        check(big.empty() && small.size() == 100, "a big buffer goes to the running worker and a small one stays with its owner");
        w.Stop();
    }
}

// What a hostile host can make this side hold or write. Its Begins have no budget here, so the bounds are the outbox's,
// the tally's and the sink's guard.
void TestHostFlood(Checker& check, LogCapture& held) {
    // An unregistered type: nothing owed a sink, and the outbox stops at its bound.
    RxRig o;
    for (uint32_t i = 1; i <= 100; ++i) o.Begin(o.host, MkBegin(i, 7, 1, 1, 0, 0));
    check(o.rx.Count().outbox == BulkReceiver::kOutboxLimit && o.violations.empty(),
          "a host's Begins of an unregistered type stop at the outbox bound");
    // A REGISTERED type: a refusal carries a sink call, and is bounded the same way (the one stated exception to one
    // Aborted per Begin: a Begin dropped at a full outbox, its id consumed, never reaches the sink).
    RxRig f;
    constexpr uint32_t kFlood = 1000, kLimit = static_cast<uint32_t>(BulkReceiver::kOutboxLimit);
    for (uint32_t i = 1; i <= kFlood; ++i) f.Begin(f.host, MkBegin(i, kPic, 300u << 10, 300u << 10, 0, 0));
    check(f.rx.Count().outbox == BulkReceiver::kOutboxLimit && f.violations.empty(),
          "a host's refusals of a registered type stop at the outbox bound, the client staying");
    held.Clear();
    f.rx.Tick();
    check(f.other.Aborts(f.K(f.host, kLimit)) == 1 &&
              f.other.Aborts(f.K(f.host, kLimit + 1)) == 0 && f.other.Keys().size() == kLimit,
          "the first refusals reach the sink's Aborted once each and the dropped Begins never reach it");
    check(held.Count(ue_wrap::log::Level::Warn) == 1, "the refusals and the drops are said as one line through the tally");
    f.Begin(f.host, MkBegin(kFlood + 1, kPic, 10, 10, 0, 0));
    f.rx.Tick();
    check(f.other.Admits(f.K(f.host, kFlood + 1)) == 1 && f.rx.Count().receiving == 1,
          "the dropped ids were consumed: the next honest id is the one after them");
    f.rx.EndAll();
    AuditSink(check, f.other, &f.ends, "host flood");

    // A host's malformed Begins: each counted for the drill, the log says two lines (the refusal of the skipped id and
    // the malformed reason), never one a message.
    RxRig m;
    const uint32_t stayedBefore = Events().hostStayed.load();
    BulkBeginPayload bad = MkBegin(1, kPic, 10, 10, 0, 0);
    bad.reserved = 1;
    held.Clear();
    for (int i = 0; i < 200; ++i) m.Begin(m.host, bad);
    m.rx.Tick();
    check(Events().hostStayed.load() - stayedBefore == 200 && m.violations.empty(),
          "a host's malformed messages are each counted and the client stays");
    check(held.Count(ue_wrap::log::Level::Warn) <= 2, "two hundred malformed messages of a host are said in at most two lines");
}

// A sink whose Apply throws: that stream ends Aborted(sink-refused) with its End, and the drain goes on to the next.
void TestApplyThrows(Checker& check) {
    RxRig r;
    r.other.applyThrows = true;
    const Bytes data = Pattern(100, 3);
    r.Stream(r.client, 1, kPic, data);
    r.Stream(r.host, 1, kSave, data);
    r.Settle();
    check(r.other.AbortedWith(r.K(r.client, 1), Reason::SinkRefused) && r.other.Applies(r.K(r.client, 1)) == 0 &&
              r.EndsFor(1, Reason::SinkRefused) == 1,
          "a sink whose Apply throws ends that stream Aborted(sink-refused), answered once");
    check(r.save.Applies(r.K(r.host, 1)) == 1 && r.EndsFor(1, Reason::Applied) == 1,
          "the drain goes on: the next result applies");
    r.other.applyThrows = false;
    r.Stream(r.client, 2, kPic, data);
    r.Settle();
    check(r.other.Applies(r.K(r.client, 2)) == 1 && r.rx.Count().receiving == 0 && r.rx.Count().validating == 0,
          "the throwing stream's charge was released: the type takes the next stream");
    AuditSink(check, r.other, &r.ends, "apply throws");
    AuditSink(check, r.save, &r.ends, "apply throws (save)");
}

// The line each ended stream owes: an applied stream says its one INFO line, whatever its type (a peer's applied
// streams are bounded by its flood bucket); a failed end of another type goes through a tally's window, so a sender
// whose streams keep failing cannot make the log the cost.
void TestEndLines(Checker& check, LogCapture& held) {
    const Bytes data = Pattern(300, 8);
    RxRig s;
    s.Stream(s.client, 1, kPic, data);
    s.Settle();
    check(held.Count(ue_wrap::log::Level::Info) == 1, "an applied stream of the Save's type says its one line");
    held.Clear();
    RxRig r;
    for (uint32_t id = 1; id <= 20; ++id) {
        r.Stream(r.client, id, kLow, data);
        r.Settle();
    }
    check(r.other.Applies(r.K(r.client, 20)) == 1 && held.Count(ue_wrap::log::Level::Info) == 20 &&
              held.Count(ue_wrap::log::Level::Warn) == 0,
          "twenty applied streams of another type say one INFO line each, and no WARN");
    held.Clear();
    r.other.applyThrows = true;
    for (uint32_t id = 21; id <= 40; ++id) {
        r.Stream(r.client, id, kLow, data);
        r.Settle();
    }
    r.other.applyThrows = false;
    check(held.Count(ue_wrap::log::Level::Warn) == 1, "twenty failed ends of another type say one tally line, not twenty");
}

// A wide string reaches the log in UTF-8 whatever the process locale is: a user name outside ASCII is in the Save's paths.
void TestLogUtf8(Checker& check, LogCapture& held) {
    BULK_LOGI("path '%ls' written", L"C:\\Users\\\u041f\u0440\u0438\u0432\u0435\u0442\\Saved");
    check(held.Count(ue_wrap::log::Level::Info) == 1 &&
              held.Holds("path 'C:\\Users\\\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82\\Saved' written"),
          "a wide string with non-ASCII text is logged whole, as UTF-8");
}

// The Picture type's pieces: its meta is canonical or malformed, its spec never deflates, and its sink is handed the sizes
// the Begin announced (a kind's bound is held to them before a byte is received).
void TestPictureType(Checker& check) {
    PictureMeta m;
    m.key = 0x1122334455667788ull;
    m.kind = 3;
    m.revision = 77;
    uint8_t wire[kMetaBytes];
    EncodePictureMeta(m, wire);
    PictureMeta back;
    check(DecodePictureMeta(wire, back) && back.key == m.key && back.kind == 3 && back.flags == 0 && back.revision == 77,
          "a picture meta round-trips");
    uint8_t padBent[kMetaBytes];
    std::memcpy(padBent, wire, sizeof(wire));
    padBent[kMetaBytes - 1] = 1;
    check(!DecodePictureMeta(padBent, back), "a picture meta with a non-zero pad byte is malformed");
    uint8_t flagBent[kMetaBytes];
    std::memcpy(flagBent, wire, sizeof(wire));
    flagBent[10] = 1;  // the low byte of `flags`
    check(!DecodePictureMeta(flagBent, back), "a picture meta with a flag nobody defined is malformed");

    TestSink sink;
    const TypeSpec spec = PictureSpec(&sink);
    check(!spec.allowDeflate && spec.maxBytes == spec.maxRawBytes && spec.type == kTypePicture &&
              spec.directions == (kHostToClient | kClientToHost) && !spec.emptyAllowed && !spec.preWorld,
          "the Picture type never deflates and flows both ways");

    TypeRegistry types;
    BulkWorker worker;
    types.Register(spec);
    BulkReceiver rx(types, worker);
    BulkReceiver::Hooks h;
    h.violation = [](const Peer&, Violation, const char*) {};
    h.worldReady = [](const Peer&) { return true; };
    h.queueEnd = [](const Peer&, const BulkEndPayload&) { return true; };
    rx.SetHooks(std::move(h));
    const Peer client{10, 1, true};
    const BulkBeginPayload plain = MkBegin(1, kTypePicture, 100, 100, 0, 0);
    const BulkBeginPayload packed = MkBegin(2, kTypePicture, 50, 100, kFlagDeflated, 0);
    rx.OnBegin(client, reinterpret_cast<const uint8_t*>(&plain), sizeof(plain), 1000);
    rx.OnBegin(client, reinterpret_cast<const uint8_t*>(&packed), sizeof(packed), 1000);
    rx.Tick();
    const uint64_t k1 = (10ull << 32) | 1, k2 = (10ull << 32) | 2;
    check(sink.Announced(k1) == std::make_pair(100u, 100u), "the sink is handed the Begin's announced sizes");
    check(sink.Admits(k2) == 0 && sink.AbortedWith(k2, Reason::Bound), "a deflated Begin of the Picture type is refused bound");
    rx.EndAll();
    check(sink.AbortedWith(k1, Reason::Leaving), "the admitted Picture stream ends once, at the receiver's end");

    // The Save's share: held only for the Picture type, only while a Save streams elsewhere, and refilled at its share
    // of the link's delivery.
    coop::net::bulk::Share share;  // qualified: the rig has a function of this name
    const size_t chunk = sizeof(BulkChunkHeader) + kBulkChunkBytes;
    check(share.Allows(kTypePicture, 7, false, 100 * 1024, chunk, 1000) && share.Allows(kTypeDevHigh, 7, true, 100 * 1024, chunk, 1000),
          "the share holds neither a Picture with no Save elsewhere nor another type");
    check(share.Allows(kTypePicture, 7, true, 100 * 1024, chunk, 1000), "a held connection's first chunk goes at once");
    share.Spend(7, chunk);
    check(!share.Allows(kTypePicture, 7, true, 100 * 1024, chunk, 1000), "the next chunk waits while the share is spent");
    check(share.Allows(kTypePicture, 7, true, 100 * 1024, chunk, 2200), "the share refills with the link's delivery");
}

bool RunSelftestBody() {
    const auto started = std::chrono::steady_clock::now();
    Checker check;
    {
        LogCapture held;
        Scenario(held, check, "bulk selftest: happy paths", TestHappyPaths);
        Scenario(held, check, "bulk selftest: refusals", TestRefusals);
        Scenario(held, check, "bulk selftest: id rules", TestIdRules);
        Scenario(held, check, "bulk selftest: chunk rules", TestChunkRules);
        Scenario(held, check, "bulk selftest: endings", TestEndings);
        Scenario(held, check, "bulk selftest: host flood", TestHostFlood);
        Scenario(held, check, "bulk selftest: apply throws", TestApplyThrows);
        Scenario(held, check, "bulk selftest: end lines", TestEndLines);
        Scenario(held, check, "bulk selftest: utf-8 log", TestLogUtf8);
        Scenario(held, check, "bulk selftest: roundtrips", TestRoundtrips);
        Scenario(held, check, "bulk selftest: sender rules", TestSenderRules);
        Scenario(held, check, "bulk selftest: sender faults", TestSenderFaults);
        Scenario(held, check, "bulk selftest: misbehaviour", TestMisbehaviour);
        Scenario(held, check, "bulk selftest: threaded", TestThreaded);
        Scenario(held, check, "bulk selftest: coalesce", TestCoalesce);
        Scenario(held, check, "bulk selftest: picture type", TestPictureType);
    }
    const long long ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
    if (check.pass == check.total) {
        UE_LOGI("bulk selftest: ALL PASS (%d checks) in %lld ms", check.total, ms);
        return true;
    }
    UE_LOGE("bulk selftest FAIL: %d of %d checks passed (a failing scenario printed its muted lines above)",
            check.pass, check.total);
    return false;
}

}  // namespace
}  // namespace selftest

// Once per process: nothing the cases read changes between sessions (each builds its own registry), so a session
// start returns the first run's verdict without output.
bool RunSelftest() {
    static std::once_flag ran;
    static bool verdict = false;
    std::call_once(ran, [] { verdict = selftest::RunSelftestBody(); });
    return verdict;
}

}  // namespace coop::net::bulk
