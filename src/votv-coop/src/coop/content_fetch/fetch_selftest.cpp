// coop/content_fetch/fetch_selftest.cpp -- the module's boot selftest, on tables, serve objects and a sink of its own with
// two made-up kinds: no session, no engine, no shared state. Here the client's table: its states, how an ask fails and
// the bounds; fetch_selftest_store.cpp has the kept files, fetch_selftest_wire.cpp the sink, the host, and both sides wired
// to each other.

#include "fetch_selftest.h"

#include "coop/content_fetch/content_fetch.h"  // RunSelftest
#include "coop/net/bulk/file_type.h"

#include <mutex>

namespace coop::content_fetch {
namespace selftest {
namespace {

namespace B = coop::net::bulk;

// ---- a row of the states each ----

void TestStates(Checker& check) {
    Client c;
    const Id a = Mk(1);
    c.t.Need(kA, a, kSize);
    check(c.t.Need(kA, a, kSize) == FetchTable::Needed::Known && c.t.Waiting() == 1, "a second Need of a living entry does nothing");
    c.Pump(kShut);
    c.Pump(kShowNone);
    c.Pump(kAllUnshown);
    check(c.wants.empty(), "Waiting stays while the kind may not both show and download");
    c.Pump();
    c.Pump();
    check(c.wants.size() == 1 && c.t.Outstanding() == 1 && c.t.Waiting() == 0, "two Needs are one ask");
    c.t.Announced(kA, a, kSize);
    c.Pump();
    check(c.wants.size() == 1, "Announced on an ask that is out sends no second one");
    check(c.Whole(a) && c.t.Outstanding() == 1, "a whole stream waits to land, holding its slot");
    c.Land();
    check(c.landed.size() == 1 && c.t.Entries() == 0 && c.t.Records() == 0 && c.t.CountsOf(kA).landed == 1,
          "a kept product ends the entry");
    check(c.Ask(a), "Need after Kept is a new entry");

    c.answer = Landed::NoRoom;
    const Id b = Mk(2);
    check(c.Whole(a) && c.Ask(b) && c.Whole(b), "two more products arrive");
    c.Land();
    c.Land();
    check(c.t.Entries() == 2 && c.t.Outstanding() == 0, "no room holds no slot");
    c.t.Need(kA, a, kSize);
    c.t.Announced(kA, a, kSize);
    c.Pump();
    check(c.wants.size() == 3 && c.t.Waiting() == 0, "NoRoom is not woken by Need, nor by Announced");
    c.t.RoomCame(kB);
    c.t.RoomCame(kA);
    check(c.t.Waiting() == 1, "RoomCame wakes the oldest NoRoom entry of its kind alone");
    c.t.Forget(kA, b);
    check(c.t.Entries() == 1, "Forget of a NoRoom entry drops it at once");
    c.t.Forget(kA, a);
    check(c.t.Entries() == 0 && c.t.Waiting() == 0, "Forget of a Waiting entry drops it at once");

    c.answer = Landed::Kept;
    check(c.Ask(a) && c.t.Denied(kA, a, DenyWhy::NeverAnnounced, c.now), "a denial ends the ask");
    check(c.Said(Told::Denied, rule::kNeverAnnounced) == 1 && c.t.CountsOf(kA).asked == 3, "a denied ask is told and counted nowhere");
    c.t.Need(kA, a, kSize);
    c.Pump();
    check(c.wants.size() == 4 && c.t.Waiting() == 0, "Denied is not woken by Need");
    c.t.Announced(kA, a, kSize);
    c.Pump();
    check(c.wants.size() == 5, "Announced opens a Denied entry");
    check(c.t.Denied(kA, a, DenyWhy::NoLongerKept, c.now) && c.Said(Told::Denied, rule::kNoLongerKept) == 1,
          "no longer kept is a denial too");
    c.t.Forget(kA, a);
    check(c.t.Entries() == 0, "Forget of a Denied entry drops it at once");

    check(c.Ask(a), "an ask to forget");
    c.t.Forget(kA, a);
    check(c.t.Outstanding() == 1 && c.Whole(a), "a forgotten ask runs to its end");
    const size_t landedBefore = c.landed.size();
    c.Land();
    check(c.landed.size() == landedBefore && c.t.Entries() == 0, "a product nobody wants is dropped");

    check(c.Ask(a) && c.Whole(a), "a product to be hidden");
    c.Land(kShut);
    check(c.landed.size() == landedBefore && c.t.Waiting() == 1 && c.t.Outstanding() == 0,
          "a product the kind may not show is dropped and the wish waits");
    c.Pump();
    check(c.Whole(a), "shown again, it is asked for again");
    c.answer = Landed::Refuse;
    c.Land();
    check(c.t.Refused(kA, a) && c.Said(Told::Refused, rule::kKindRefused) == 1 && c.t.Need(kA, a, kSize) == FetchTable::Needed::Refused,
          "a product the kind refuses is refused for the connection");

    c.answer = Landed::Kept;
    check(c.Ask(b), "an ask before the world changes");
    c.t.WorldChange();
    check(c.t.Entries() == 0 && c.t.Outstanding() == 0 && c.t.Refused(kA, a) && c.t.CountsOf(kA).asked == 0,
          "a world change drops every entry but the refused");
    c.t.Disconnect();
    check(!c.t.Refused(kA, a) && c.t.Charged() == 0 && c.t.Records() == 0, "a disconnect drops the refused and the charge too");
}

// ---- how an ask fails ----

void TestFailures(Checker& check) {
    Client c;
    const Id a = Mk(10);
    c.t.Need(kA, a, kSize);
    for (int n = 1; n <= 3; ++n) {
        c.Pump();
        check(c.wants.size() == static_cast<size_t>(n) && c.t.Denied(kA, a, DenyWhy::SendFailed, c.now), "a send failure ends the ask");
        if (n == 3) break;
        check(c.Said(Told::Retried, rule::kSendFailed) == 1, "the first two are retried");
        c.now += FetchTable::kRetryMs - 1;
        c.t.Announced(kA, a, kSize);
        c.Pump();
        check(c.wants.size() == static_cast<size_t>(n), "not again before the wait is over, whoever names it");
        c.now += 1;
    }
    check(c.t.Refused(kA, a) && c.Said(Told::Refused, rule::kThird) == 1 && c.t.CountsOf(kA).failed == 1 && c.t.CountsOf(kA).asked == 1,
          "the third send failure of one id refuses it and counts one failed file");

    const Id b = Mk(11);
    for (int n = 1; n <= 3; ++n) {
        c.t.Need(kA, b, kSize);
        c.Pump();
        check(c.Admit(b), "a stream begins");
        check(!c.t.Denied(kA, b, DenyWhy::SendFailed, c.now), "a denial that finds the stream begun is dropped");
        c.t.Aborted(c.stream, false, c.now);
        check(c.Said(n < 3 ? Told::Retried : Told::Refused, n < 3 ? rule::kBroken : rule::kThird) == 1, "a broken stream is a fault");
        check(c.t.Denied(kA, b, DenyWhy::SendFailed, c.now) && c.t.OwnEndDenials() == static_cast<uint32_t>(n),
              "the denial a broken stream draws is expected, and counted");
        c.now += FetchTable::kRetryMs;
    }
    check(c.t.Refused(kA, b) && c.t.Entries() == 0, "the third broken stream refuses the id");

    for (int delta = -1; delta <= 1; delta += 2) {
        const Id s = Mk(static_cast<uint16_t>(20 + delta));
        check(c.Ask(s) && !c.Admit(s, kSize + delta), "a stream one byte off the announced size is refused at its Begin");
        const uint32_t taken = c.t.DenialsTaken();
        check(c.t.Denied(kA, s, DenyWhy::SendFailed, c.now) && !c.t.Denied(kA, s, DenyWhy::SendFailed, c.now) &&
                  c.t.DenialsTaken() == taken,
              "the host's denial of a stream this peer refused ends no ask, and is expected once");
        check(c.Said(Told::Refused, rule::kSize) == 1 && c.t.Refused(kA, s) && c.t.Outstanding() == 0 && c.t.Records() == 0,
              "and the id is refused at the next Collect");
    }

    const Id v = Mk(30);
    check(c.Ask(v) && c.Admit(v), "a stream to be judged");
    c.t.Verdict(c.stream, "the made-up rule");
    c.t.Aborted(c.stream, false, c.now);
    check(c.t.Refused(kA, v) && c.Said(Told::Refused, "the made-up rule") == 1, "a refusing check refuses the id at once, with its rule");

    const Id w = Mk(31);
    check(c.Ask(w) && c.Admit(w), "a stream that is cut");
    c.t.Verdict(c.stream, "the made-up rule");
    c.t.Aborted(c.stream, true, c.now);
    check(!c.t.Refused(kA, w) && c.t.Outstanding() == 1 && c.t.Records() == 0, "cut for a world or a departure, only the record goes");
    check(c.t.Denied(kA, w, DenyWhy::SendFailed, c.now), "and the host's denial of it ends the ask");
    c.Pump();
    check(c.Whole(w), "with no fault: the id is asked for again at once");
    c.Land();

    check(!c.Admit(Mk(99)) && c.Said(Told::Unasked, rule::kUnasked) == 1, "a stream no ask names is refused and told");
    const Id x = Mk(32);
    check(c.Ask(x) && c.Admit(x) && !c.Admit(x) && c.Said(Told::Unasked, rule::kSecond) == 1, "a second stream for one ask is refused");
    c.t.Aborted(c.stream, false, c.now);
    check(c.t.Outstanding() == 1 && c.t.Records() == 1, "and its end touches no living ask");

    const Id y = Mk(33);
    check(c.Ask(y) && c.Admit(y), "a stream admitted before the world changes");
    c.t.WorldChange();
    check(!c.t.Arrived(c.stream, Product()) && c.t.Denied(kA, y, DenyWhy::SendFailed, c.now),
          "a stream of the world gone ends refused, and its denial is expected with no new ask");

    c.t.SetWantcheckOff(true);
    check(c.Admit(Mk(98)) && c.t.Arrived(c.stream, Product()) && c.Said(Told::Refused, rule::kAdmittedUnasked) == 1 &&
              c.t.Entries() == 0,
          "with the red a stream no ask names is admitted, lands nowhere and is told");
}

// ---- which waiting file goes next ----

void TestOrder(Checker& check) {
    constexpr uint32_t kBig = FetchTable::kBigBytes + 1;
    {
        Client c(B::kFileMaxBytes);
        c.t.Need(kA, Mk(1), kBig);
        c.t.Need(kA, Mk(2), 3 * kSize);
        c.t.Need(kA, Mk(3), kSize);
        c.t.Need(kB, Mk(4), kSize);
        c.Pump();
        check(c.wants.size() == 4 && c.wants[0].id == Mk(3) && c.wants[1].id == Mk(4) && c.wants[2].id == Mk(2) &&
                  c.wants[3].id == Mk(1),
              "the smallest waiting file is asked for first, the oldest among equals");
    }
    {
        Client c(B::kFileMaxBytes);
        c.t.Need(kA, Mk(1), FetchTable::kBigBytes);
        c.t.Need(kA, Mk(2), FetchTable::kBigBytes);
        c.Pump();
        check(c.wants.size() == 2, "a file of 2 MB is not a big one");
    }
    {
        Client c(B::kFileMaxBytes);
        c.t.Need(kA, Mk(1), kBig);
        c.t.Need(kB, Mk(2), kBig);
        c.Pump();
        check(c.wants.size() == 1 && c.t.Outstanding() == 1 && c.t.Waiting() == 1, "big files take one slot between them");
        c.Pump();
        check(c.t.Asleep(), "with only big files waiting and their slot taken, Pump sleeps");
        c.t.Need(kA, Mk(3), kSize);
        c.Pump();
        check(c.wants.size() == 2 && c.wants[1].id == Mk(3), "a small file does not wait behind the big ones");
        check(c.Whole(Mk(1), kBig), "the first big file arrives");
        c.Pump();
        check(c.wants.size() == 2, "and holds the big slot until it lands");
        c.Land();
        c.Pump();
        check(c.wants.size() == 3 && c.wants[2].id == Mk(2), "then the second is asked for");
    }
    {
        Client c(B::kFileMaxBytes);
        c.Keep(Mk(1));
        c.Keep(Mk(2));
        c.t.Need(kA, Mk(1), kBig);
        c.t.Need(kA, Mk(2), kBig);
        c.Pump();
        check(c.reads.size() == 1 && c.wants.empty(), "a kept big file is read one at a time too");
    }
    {
        Client c(B::kFileMaxBytes);
        c.t.Need(kA, Mk(1), kBig);
        for (uint16_t n = 2; n < 8; ++n) c.t.Need(kA, Mk(n), kSize);
        c.Pump();
        bool smalls = c.wants.size() == FetchTable::kSlotsMax;
        for (size_t i = 0; smalls && i < FetchTable::kSlotsMax; ++i) {
            smalls = !(c.wants[i].id == Mk(1)) && c.Whole(c.wants[i].id);
            c.Land();
        }
        c.Pump();
        check(smalls && c.wants.size() == 7 && c.wants.back().id == Mk(1),
              "a big file is asked for once the small ones run out");
    }
}

// ---- the bounds ----

void TestBounds(Checker& check) {
    {
        Client c;
        for (uint16_t n = 0; n < 3; ++n) {
            c.t.Need(kA, Mk(n), kSize);
            c.t.Need(kB, Mk(n), kSize);
        }
        c.Pump();
        check(c.wants.size() == FetchTable::kSlotsMax && c.t.Waiting() == 2, "four asks over all kinds");
        check(!c.Admit(Mk(2), kSize, kA), "a stream for an id still waiting is refused");
    }
    {
        Client c;
        const Id a = Mk(40);
        check(c.Ask(a) && !c.Admit(a, kSize, kB) && c.Admit(a), "a stream under the other kind does not answer the ask");
        c.t.Verdict(c.stream, "the made-up rule");
        c.t.Aborted(c.stream, false, c.now);
        check(c.t.Refused(kA, a) && !c.t.Refused(kB, a) && c.Ask(a, kSize, kB), "one id under two kinds is two files");
        check(c.t.Need(kA, Mk(41), 0) == FetchTable::Needed::Oversize && c.t.Need(kA, Mk(41), (1u << 20) + 1) == FetchTable::Needed::Oversize,
              "a file announced empty or past its kind's largest is never asked for");
    }
    {
        Client c;
        for (uint16_t n = 0; n < FetchTable::kRefusedPerKind; ++n) {
            const Id id = Mk(static_cast<uint16_t>(100 + n));
            if (!c.Ask(id) || !c.Admit(id)) break;
            c.t.Verdict(c.stream, "the made-up rule");
            c.t.Aborted(c.stream, false, c.now);
        }
        uint8_t kind = 0;
        check(c.t.TakeStopped(kind) && kind == kA && !c.t.TakeStopped(kind), "a full refused list is said once");
        check(c.t.Need(kA, Mk(9000), kSize) == FetchTable::Needed::Stopped && c.t.Refused(kA, Mk(100)) && c.Ask(Mk(9000), kSize, kB),
              "a full refused list does not forget: its kind asks for nothing more, the other goes on");
    }
    {
        Client c;
        for (uint16_t n = 0; n < FetchTable::kEntriesMax; ++n) c.t.Need(kA, Mk(n), kSize);
        check(c.t.Need(kB, Mk(0), kSize) == FetchTable::Needed::Full && c.t.Entries() == FetchTable::kEntriesMax, "the table holds 512");
    }
    {
        Client c(B::kFileMaxBytes);
        check(c.Ask(Mk(1), 1) && c.t.Charged() == FetchTable::kChargeLeast && c.Whole(Mk(1), 1) &&
                  c.t.Charged() == FetchTable::kChargeLeast,
              "a tiny file is counted as 64 KB");
        c.Land();
        check(c.Ask(Mk(2)) && c.t.Denied(kA, Mk(2), DenyWhy::NeverAnnounced, c.now) && c.t.Charged() == 2 * FetchTable::kChargeLeast,
              "a denied ask costs 64 KB and nothing is given back");
        for (uint16_t n = 10; n < 25; ++n) {   // fifteen files of 16 MB
            if (!c.Ask(Mk(n), B::kFileMaxBytes) || !c.Whole(Mk(n), B::kFileMaxBytes)) break;
            c.Land();
        }
        check(c.t.Charged() == 2 * FetchTable::kChargeLeast + 15ull * B::kFileMaxBytes, "an ask and its stream charge the file's size");
        check(!c.t.TakeBoundReached(), "the bound is not reached yet");
        check(!c.Ask(Mk(50), B::kFileMaxBytes) && c.t.TakeBoundReached() && !c.t.TakeBoundReached(), "past 256 MB nothing is asked, said once");
        c.t.WorldChange();
        check(!c.Ask(Mk(50), B::kFileMaxBytes), "a world change does not reset the charge");
    }
}

}  // namespace

bool RunSelftestBody() {
    Checker check;
    TestStates(check);
    TestFailures(check);
    TestOrder(check);
    TestBounds(check);
    TestBook(check);
    TestKept(check);
    TestSink(check);
    TestHost(check);
    TestReady(check);
    TestPair(check);
    if (check.pass == check.total) {
        UE_LOGI("content_fetch selftest: ALL PASS (%d checks)", check.total);
        return true;
    }
    UE_LOGE("content_fetch selftest FAIL: %d of %d checks passed", check.pass, check.total);
    return false;
}

}  // namespace selftest

bool RunSelftest() {
    static std::once_flag ran;
    static bool verdict = false;
    std::call_once(ran, [] { verdict = selftest::RunSelftestBody(); });
    return verdict;
}

}  // namespace coop::content_fetch
