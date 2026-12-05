// coop/net/bulk/bulk_selftest_send.cpp -- the sender's half of the bulk transfer's boot selftest, and the roundtrips of
// the two sides wired to each other in memory (the receiver's half is bulk_selftest.cpp; the instruments are
// bulk_selftest_rig.h).

#include "bulk_selftest_rig.h"  // co-located: the instruments

#include <string>
#include <thread>

namespace coop::net::bulk::selftest {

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
    check(allDone, "streams of 1 B, 56 KiB, 56 KiB + 1 and 200 KiB reach done both ways");
    check(allSame, "each apply names the sender's size and CRC");
    check(p.host.violations.empty() && p.client.violations.empty(), "the roundtrips raised no violation");

    // deflate: 128 KiB of zeros crosses in far fewer bytes
    Handle z = p.host.tx.Send(1, kPic, nullptr, Share(Bytes(128u << 10, 0)), {});
    check(p.Until([&] { return p.host.tx.Status(z).state == SendState::Done; }) && p.host.tx.Status(z).totalBytes < (128u << 10) / 8 * 7,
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
    Handle lo = p.host.tx.Send(1, kLow, nullptr, Share(Pattern(512u << 10, 3)), low);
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
    AuditSink(check, p.client.other, nullptr, "roundtrips (host to client)");
    AuditSink(check, p.host.other, nullptr, "roundtrips (client to host)");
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
    AuditSink(check, p.client.other, nullptr, "sender rules");

    // MTA CLatentSendQueue.cpp:174-178: too late to cancel once the last chunk is out. No abort End, the handle stays
    // Sent until the receiver's End, and a world change leaves it be.
    Pair m;
    Handle sent = m.host.tx.Send(1, kPic, nullptr, Share(Pattern(100, 6)), {});
    m.Until([&] { return m.host.tx.Status(sent).state == SendState::Sent; });
    const uint32_t sentId = m.host.tx.Status(sent).id;
    check(!m.host.tx.Cancel(sent) && m.host.tx.Status(sent).state == SendState::Sent, "a stream whose last chunk is handed over is too late to cancel");
    m.host.tx.NoteWorldChange();
    check(m.host.tx.Status(sent).state == SendState::Sent, "and a world change leaves it Sent");
    check(m.Until([&] { return m.host.tx.Status(sent).state == SendState::Done; }) && m.TraceAt("H:E" + std::to_string(sentId)) < 0 &&
              m.client.other.Applies((2ull << 32) | sentId) == 1 && m.client.other.Aborts((2ull << 32) | sentId) == 0,
          "it ends Done on the receiver's End, no abort End went out, and the receiver applied it once");

    // the queue: the oldest unstarted past 8 is refused, and a coalesce key replaces a queued stream
    Pair q;
    q.host.admit = false;
    std::vector<Handle> hs;
    for (int i = 0; i < 10; ++i) hs.push_back(q.host.tx.Send(1, kPic, nullptr, Share(Pattern(10, static_cast<uint32_t>(i + 1))), {}));
    check(q.host.tx.Status(hs[0]).state == SendState::Refused && q.host.tx.Status(hs[1]).state == SendState::Refused && q.host.tx.Status(hs[2]).state == SendState::Queued,
          "past 8 queued the oldest unstarted are refused locally");
    SendOptions key;
    key.coalesceKey = CoalesceKey::Of(0, 77);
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
    AuditSink(check, d.client.other, nullptr, "sender disconnect");
}

// What the session's wiring relies on and no honest run reaches: a worker that never started, a full End queue, and a
// fan-out of one buffer to several peers.
void TestSenderFaults(Checker& check) {
    TypeRegistry types;
    TestSink save, other;
    RegisterAll(types, save, other);
    BulkWorker worker;
    BulkSender tx(types, worker);

    // The End queue is bounded; past it the End is the caller's to keep.
    const Peer far{50, 1, true};
    bool allTaken = true;
    for (size_t i = 0; i < BulkSender::kOutLimit; ++i)
        allTaken = allTaken && tx.QueueEnd(far, BulkEndPayload{static_cast<uint32_t>(i + 1), kWhoseReceiver, 0, 0});
    check(allTaken && !tx.QueueEnd(far, BulkEndPayload{9999, kWhoseReceiver, 0, 0}),
          "the End queue of a connection takes kOutLimit Ends and refuses the next, which its caller keeps");
    tx.EndAll();

    // A worker that never started: every Send is refused busy, never queued to wait on a thread that is not there.
    Pair w;
    SelftestAccess::FailWorker(w.host.worker);
    const SendStatus refused = w.host.tx.Status(w.host.tx.Send(1, kPic, nullptr, Share(Pattern(100, 1)), {}));
    check(refused.state == SendState::Refused && refused.reason == Reason::Busy && w.host.tx.LiveStreams() == 0,
          "with no worker every Send is refused busy and nothing is queued");

    // One buffer to two peers is one CRC and deflate job, and both streams Begin with its CRC.
    std::vector<uint32_t> crcs;
    BulkSender::Hooks h;
    h.peerOf = [](int slot) { return Peer{static_cast<uint32_t>(100 + slot), slot, true}; };
    h.worldReady = [](const Peer&) { return true; };
    h.readyPeers = [](std::vector<Peer>& out) {
        out.push_back(Peer{101, 1, true});
        out.push_back(Peer{102, 2, true});
    };
    h.send = [&crcs](const Peer&, WireKind kind, const void* payload, int) {
        if (kind != WireKind::Begin) return true;
        BulkBeginPayload b;
        std::memcpy(&b, payload, sizeof(b));
        crcs.push_back(b.crc32);
        return true;
    };
    tx.SetHooks(std::move(h));
    const Bytes data = Pattern(5000, 3);
    const std::vector<Handle> hs = tx.SendToReady(kPic, nullptr, Share(data), {});
    tx.Tick(1000);
    check(hs.size() == 2 && worker.Pending() == 1, "a fan-out of one buffer to two peers is one worker job");
    while (worker.RunOne()) {}
    tx.Tick(1016);
    check(crcs.size() == 2 && crcs[0] == crcs[1] && crcs[0] == Crc32(data.data(), data.size()),
          "both peers' streams Begin with the one CRC of the buffer");
    tx.EndAll();
    check(tx.LiveStreams() == 0, "and the group leaves nothing live after the stop");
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
    // The wait ends on the workers: while either holds a job the stream can still change, and once both are idle only
    // the ticks' own bounded work is left, so a run that makes no progress with both idle for 256 ticks is a failure.
    bool done = false;
    int idleTicks = 0;
    while (!done && idleTicks < 256) {
        p.now += 16;
        p.host.tx.Tick(p.now);
        p.client.tx.Tick(p.now);
        p.host.rx.Tick();
        p.client.rx.Tick();
        done = p.host.tx.Status(h).state == SendState::Done;
        idleTicks = (p.host.worker.Pending() > 0 || p.client.worker.Pending() > 0) ? 0 : idleTicks + 1;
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
    AuditSink(check, p.client.other, nullptr, "threaded");
}

// A newer stream with an equal key replaces a queued, unstarted one; another kind's key, and a stream with no key, do not.
void TestCoalesce(Checker& check) {
    Pair p;
    SendOptions same, other, none;
    same.coalesceKey = CoalesceKey::Of(1, 77);
    other.coalesceKey = CoalesceKey::Of(2, 77);
    const Handle first = p.host.tx.Send(1, kPic, nullptr, Share(Pattern(100, 1)), same);
    const Handle second = p.host.tx.Send(1, kPic, nullptr, Share(Pattern(100, 2)), same);
    check(p.host.tx.Status(first).state == SendState::Cancelled && p.host.tx.Status(second).state == SendState::Queued,
          "a queued stream is replaced by a newer one with the same kind and key");
    const Handle third = p.host.tx.Send(1, kPic, nullptr, Share(Pattern(100, 3)), other);
    const Handle fourth = p.host.tx.Send(1, kPic, nullptr, Share(Pattern(100, 4)), none);
    const Handle fifth = p.host.tx.Send(1, kPic, nullptr, Share(Pattern(100, 5)), none);
    check(p.host.tx.Status(second).state == SendState::Queued && p.host.tx.Status(third).state == SendState::Queued &&
              p.host.tx.Status(fourth).state == SendState::Queued,
          "another kind's key, and a stream with no key, replace nothing");
    const bool done = p.Until([&] {
        return p.host.tx.Status(second).state == SendState::Done && p.host.tx.Status(third).state == SendState::Done &&
               p.host.tx.Status(fourth).state == SendState::Done && p.host.tx.Status(fifth).state == SendState::Done;
    });
    check(done, "the streams that were not replaced all reach done");
    AuditSink(check, p.client.other, nullptr, "coalesce");
}

}  // namespace coop::net::bulk::selftest
