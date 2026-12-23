// coop/content_fetch/fetch_selftest_store.cpp -- the selftest's cases of a kept file: a made-up disk beside the client's table
// that answers what it holds and remembers the reads it was asked for; no store and no thread.

#include "fetch_selftest.h"

namespace coop::content_fetch::selftest {
namespace {

using End = FetchTable::ReadEnd;

constexpr const char* kReadRule = "the made-up kind's rule";

// No number of the transfer line has moved.
bool Uncounted(const Client& c) {
    const Counts n = c.t.CountsOf(kA);
    return n.asked == 0 && n.landed == 0 && n.failed == 0 && n.bytesAsked == 0 && n.bytesLanded == 0;
}

void TestRead(Checker& check) {
    const Id a = Mk(1), b = Mk(2);
    Client c;
    c.Keep(a);
    c.t.Need(kA, a, kSize);
    c.diskReady = false;
    c.Pump();
    check(c.wants.empty() && c.reads.empty() && !c.t.Quiet(), "nothing moves before the disk has been looked through");
    c.diskReady = true;
    c.Pump(kAllUnshown);
    check(c.reads.empty(), "a kind that may not show reads nothing");
    c.Pump();
    check(c.reads.size() == 1 && c.wants.empty() && c.t.Outstanding() == 1 && c.t.Waiting() == 0,
          "a kept file is read, not asked for, and holds a slot");
    c.t.Need(kA, a, kSize);
    c.t.Announced(kA, a, kSize);
    c.Pump();
    check(c.reads.size() == 1 && c.wants.empty(), "Need and Announced on a read that is out start nothing");
    c.t.ReadDone(c.reads[0].first + 100, End::Product, Product(), nullptr, c.now);
    check(c.t.Outstanding() == 1, "a ticket no entry holds is thrown away");
    c.Land();
    check(c.landed.empty(), "and nothing lands before the read's own answer");
    check(c.Done() && c.t.Outstanding() == 1, "a read product waits to land");
    c.Land();
    check(c.landed.size() == 1 && c.t.Entries() == 0 && c.t.Charged() == 0 && Uncounted(c),
          "it lands, charged nothing and counted nowhere");

    Client m;
    m.Keep(a);
    m.t.Need(kA, a, kSize);
    m.Pump();
    check(m.Done(End::Miss) && m.t.Waiting() == 1 && m.t.Outstanding() == 0, "a miss waits again");
    m.Pump();
    check(m.wants.size() == 1 && m.reads.empty(), "and is asked for, whatever the disk still says it holds");
    check(m.Whole(a), "the file arrives");
    m.Land();
    check(m.landed.size() == 1 && m.t.CountsOf(kA).landed == 1, "and is counted as downloaded");

    Client p;
    p.Keep(a);
    p.t.Need(kA, a, kSize);
    p.Pump(kShowNone);
    check(p.reads.size() == 1 && p.Done(End::Miss), "a miss with downloads off");
    p.Pump(kShowNone);
    check(p.reads.empty() && p.wants.empty() && p.t.Waiting() == 1, "waits");
    p.now += FetchTable::kRetryMs - 1;
    p.Pump(kShowNone);
    check(p.reads.empty(), "not before its wait is over");
    p.now += 1;
    p.Pump(kShowNone);
    check(p.reads.size() == 1 && p.wants.empty(), "and is read again after a wait of its own, the disk's answers unmoved");

    Client r;
    r.Keep(a);
    r.t.Need(kA, a, kSize);
    r.Pump();
    check(r.Done(End::Refused, kReadRule) && r.t.Entries() == 0 && r.t.Refused(kA, a) &&
              r.Said(Told::Refused, kReadRule) == 1 && Uncounted(r),
          "a kept file the check refuses is refused, told with its rule, counted nowhere");

    Client off;
    off.Keep(b);
    off.t.Need(kA, a, kSize);
    off.t.Need(kA, b, kSize);
    off.Pump(kShowNone);
    check(off.wants.empty() && off.reads.size() == 1 && off.reads[0].second.id == b && off.t.Waiting() == 1,
          "with downloads off the kept file behind one that is not is read");
    Client on;
    on.Keep(b);
    on.t.Need(kA, a, kSize);
    on.t.Need(kA, b, kSize);
    on.Pump();
    check(on.wants.size() == 1 && on.wants[0].id == a && on.reads.size() == 1 && on.reads[0].second.id == b,
          "with downloads on the one is asked for and the other read");

    Client s;
    s.Keep(b);
    s.sends = false;
    s.t.Need(kA, a, kSize);
    s.t.Need(kA, b, kSize);
    s.Pump();
    check(s.reads.size() == 1 && s.t.Waiting() == 1 && s.wants.size() == 1, "an ask that cannot leave holds no read back");
    s.sends = true;
    s.now += FetchTable::kSendRetryMs;
    s.Pump();
    check(s.wants.size() == 2 && s.t.Waiting() == 0, "and leaves after its wait");
}

// The kind, the world and the settings change while a read is out.
void TestWhileReading(Checker& check) {
    const Id a = Mk(1);
    const auto reading = [&a](Client& c) {
        c.Keep(a);
        c.t.Need(kA, a, kSize);
        c.Pump();
        return c.reads.size() == 1;
    };
    {
        Client c;
        check(reading(c), "a read to forget");
        c.t.Forget(kA, a);
        check(c.t.Outstanding() == 1 && c.Done(), "a forgotten read runs to its end");
        c.Land();
        check(c.landed.empty() && c.t.Entries() == 0 && Uncounted(c), "and its product is dropped");
    }
    {
        Client c;
        check(reading(c), "a read to forget and want again");
        c.t.Forget(kA, a);
        c.t.Need(kA, a, kSize);
        check(c.Done(), "its answer comes");
        c.Land();
        check(c.landed.size() == 1, "a wish that came back gets the product");
    }
    for (const End end : {End::Miss, End::Refused}) {
        Client c;
        check(reading(c), "a read nobody waits for");
        c.t.Forget(kA, a);
        check(c.Done(end, kReadRule) && c.t.Entries() == 0 && !c.t.Refused(kA, a), "a miss or a refusal then only ends it");
        c.Pump();
        check(c.wants.empty(), "and nothing is asked for");
    }
    for (const bool disconnect : {false, true}) {
        Client c;
        check(reading(c), "a read a world change overtakes");
        const uint64_t old = c.reads[0].first;
        if (disconnect) c.t.Disconnect();
        else c.t.WorldChange();
        check(c.t.Entries() == 0 && c.t.Outstanding() == 0, "the entry goes with its world");
        c.t.Need(kA, a, kSize);
        c.Pump();
        check(c.reads.size() == 2 && c.wants.empty() && c.reads[1].first != old, "it is read again under a ticket of its own");
        check(c.Done() && c.t.Outstanding() == 1, "the late answer");
        c.Land();
        check(c.landed.empty(), "is thrown away");
        check(c.Done(), "the new one");
        c.Land();
        check(c.landed.size() == 1, "lands");
    }
    {
        Client c;
        check(reading(c), "a read the player hides");
        c.Pump(kShut);
        check(c.Done(), "its answer");
        c.Land(kShut);
        check(c.landed.empty() && c.t.Waiting() == 1 && c.t.Outstanding() == 0 && Uncounted(c), "is dropped and the entry waits");
        c.Pump();
        check(c.reads.size() == 1 && c.wants.empty(), "shown again, it is read again");
    }
}

// What a kind had no room for, and what the transfer line counts beside kept files.
void TestKeptCounts(Checker& check) {
    const Id a = Mk(1);
    {
        Client c;
        c.answer = Landed::NoRoom;
        check(c.Ask(a) && c.Whole(a), "a download with no room");
        c.Keep(a);
        c.Land();
        c.answer = Landed::Kept;
        c.t.RoomCame(kA);
        c.Pump();
        check(c.reads.size() == 1 && c.wants.size() == 1, "sent back by no room it is read, not asked for again");
        check(c.Done(), "the read");
        c.Land();
        const Counts n = c.t.CountsOf(kA);
        check(c.landed.size() == 2 && n.asked == 1 && n.landed == 0 && n.failed == 1, "the read adds nothing to the download's counts");
    }
    {
        Client c;
        c.answer = Landed::NoRoom;
        c.Keep(a);
        c.t.Need(kA, a, kSize);
        c.Pump();
        check(c.Done(), "a kept file with no room");
        c.Land();
        check(Uncounted(c), "is no failure of the transfer");
        c.answer = Landed::Kept;
        c.kept.clear();
        ++c.revision;
        c.t.RoomCame(kA);
        c.Pump();
        check(c.wants.size() == 1, "the file gone, it is asked for");
        check(c.Whole(a), "and arrives");
        c.Land();
        const Counts n = c.t.CountsOf(kA);
        check(n.asked == 1 && n.landed == 1 && n.bytesLanded == kSize, "and counts as landed");
    }
    {
        Client c;
        for (uint16_t i = 1; i <= 3; ++i) c.Keep(Mk(i));
        for (uint16_t i = 1; i <= 5; ++i) c.t.Need(kA, Mk(i), kSize);
        c.Pump();
        check(c.reads.size() == 3 && c.wants.size() == 1, "three reads and one ask fill the slots");
        check(c.Done() && c.Done() && c.Done() && c.Whole(Mk(4)), "all four answer");
        for (int i = 0; i < 4; ++i) c.Land();
        c.Pump();
        check(c.wants.size() == 2 && c.Whole(Mk(5)), "the fifth is asked for");
        c.Land();
        const Counts n = c.t.CountsOf(kA);
        check(c.landed.size() == 5 && n.asked == 2 && n.landed == 2 && n.bytesAsked == 2 * kSize && n.bytesLanded == 2 * kSize &&
                  n.failed == 0,
              "with three kept and two new the counts are of the two");
    }
    {
        constexpr uint16_t kRows = 256;
        Client c;
        for (uint16_t i = 0; i < kRows; ++i) {
            c.Keep(Mk(i));
            c.t.Need(kA, Mk(i), kSize);
        }
        c.Pump();
        size_t most = c.t.Outstanding();
        for (int i = 0; i < kRows && c.Done(); ++i) {
            c.Land();
            c.Pump();
            most = std::max(most, c.t.Outstanding());
        }
        check(c.landed.size() == kRows && c.wants.empty() && c.t.Entries() == 0 && most == FetchTable::kSlotsMax && Uncounted(c),
              "256 kept files are read through the four slots, none asked for");
        check(c.t.Quiet(), "and the table is quiet");
    }
}

// Pump looks again only when something may have changed.
void TestSleep(Checker& check) {
    const Id a = Mk(1), b = Mk(2);
    Client c;
    c.t.Need(kA, a, kSize);
    c.Pump(kShowNone);
    const int first = c.looked;
    check(first > 0 && c.t.Quiet(), "with nothing able to move it sleeps");
    c.now += 100'000;
    c.Pump(kShowNone);
    c.Pump(kShowNone);
    check(c.looked == first, "asleep it asks the disk nothing");
    c.t.Need(kA, b, kSize);
    check(!c.t.Quiet(), "a new entry ends the quiet");
    c.Pump(kShowNone);
    const int second = c.looked;
    check(second > first, "and it looks again");
    c.Keep(a);
    c.Pump(kShowNone);
    check(c.looked > second && c.reads.size() == 1, "as after a change of what the disk holds");
    check(c.Done(End::Miss), "a miss");
    c.Pump();
    check(c.wants.size() == 2, "as after a change of the gates");

    check(c.t.Denied(kA, a, DenyWhy::SendFailed, c.now) && c.t.Waiting() == 1, "a fault to wait out");
    c.Pump();
    const int waiting = c.looked;
    c.now += FetchTable::kRetryMs - 1;
    c.Pump();
    check(c.looked == waiting && c.wants.size() == 2, "it sleeps through the wait");
    c.now += 1;
    c.Pump();
    check(c.wants.size() == 3, "and wakes when it is over");
}

}  // namespace

void TestKept(Checker& check) {
    TestRead(check);
    TestWhileReading(check);
    TestKeptCounts(check);
    TestSleep(check);
}

}  // namespace coop::content_fetch::selftest
