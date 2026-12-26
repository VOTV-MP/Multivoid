// coop/content_fetch/fetch_selftest_book.cpp -- the selftest's cases of the book of what the host named, and of a table whose
// kind may download the listed files alone.

#include "fetch_selftest.h"
#include "offer_book.h"

#include "coop/content_policy/answer_rule.h"

namespace coop::content_fetch::selftest {
namespace {

using Standing = OfferBook::Standing;

// The made-up PC: ids here and ids the table refused.
struct Pc {
    std::vector<Id> here, refused;
    OfferBook::StandingFn Fn() {
        return [this](const FileKey& f, uint32_t) {
            if (std::find(refused.begin(), refused.end(), f.id) != refused.end()) return Standing::Refused;
            return std::find(here.begin(), here.end(), f.id) != here.end() ? Standing::Here : Standing::Absent;
        };
    }
};

void TestAnswers(Checker& check) {
    OfferBook b;
    Pc pc;
    const Id a = Mk(1), c = Mk(2), d = Mk(3), late = Mk(4);
    check(b.Announced(kA, a, 10) && b.Announced(kA, c, 20) && b.Announced(kA, d, 30) && b.Mark() == 3,
          "each new file takes the next order");
    check(!b.MayDownload(kA, a, 10) && b.Pending(kA, pc.Fn()) == 3, "nothing named may be downloaded before an answer");
    pc.here = {c};
    const OfferBook::Listing l = b.List(kA, pc.Fn());
    check(l.count == 3 && l.bytes == 40 && l.onDisk == 1, "a list counts the named files, those here apart from their bytes");
    const uint32_t upTo = b.Mark();
    b.Announced(kA, late, 40);
    b.Allow(kA, upTo);
    check(b.MayDownload(kA, a, 10) && b.MayDownload(kA, d, 30) && !b.MayDownload(kA, late, 40) && !b.MayDownload(kB, a, 10),
          "yes covers what the window listed, not a file named after it, nor another kind");
    check(b.Pending(kA, pc.Fn()) == 1, "one file named since is pending");
    check(b.MayDownload(kA, a, 9) && !b.MayDownload(kA, a, 11), "what was allowed is allowed at its size, never a larger one");
    const uint32_t mark = b.Mark();
    b.Announced(kA, a, 10);
    b.Announced(kA, a, 8);
    check(b.MayDownload(kA, a, 8) && b.Mark() == mark, "named again no larger, a file keeps its order and its yes");
    b.Announced(kA, a, 50);
    check(!b.MayDownload(kA, a, 50) && b.Mark() > mark, "named larger, it is not allowed any more and takes a new order");
    b.Deny(kA);
    check(!b.MayDownload(kA, d, 30) && b.Pending(kA, pc.Fn()) == 3, "no takes back every yes of the kind");
    b.Asked(kA, d);
    check(b.MayDownload(kA, d, 30), "a file an ask went out for may be downloaded from then on");
}

void TestNames(Checker& check) {
    OfferBook b;
    Pc pc;
    const Id a = Mk(1), c = Mk(2), bad = Mk(3);
    b.Announced(kA, a, 10);
    b.Announced(kA, c, 10);
    b.Announced(kA, bad, 10);
    pc.refused = {bad};
    check(b.List(kA, pc.Fn()).count == 2 && b.Named(kA, pc.Fn()) == 2 && b.Pending(kA, pc.Fn()) == 2,
          "a file the table refused counts nowhere");
    const uint32_t upTo = b.Mark();
    b.Unnamed(kA, c);
    check(b.Named(kA, pc.Fn()) == 1 && b.Records() == 3, "an unnamed file is counted no more, and its record stays");
    b.Allow(kA, upTo);
    check(b.MayDownload(kA, c, 10) && !b.MayDownload(kA, bad, 10), "a file the list took is allowed though unnamed since");
    b.Unnamed(kA, a);
    const uint32_t mark = b.Mark();
    b.Announced(kA, c, 10);
    check(b.Mark() == mark, "named back, an allowed file keeps its order");
    b.WorldChange();
    check(b.Named(kA, pc.Fn()) == 0 && b.MayDownload(kA, a, 10) && b.MayDownload(kA, c, 10),
          "a world change unnames every file and keeps every yes");
    b.Deny(kA);
    b.Announced(kA, a, 10);
    check(b.Mark() > mark, "named back, a file not allowed takes a new order");
    b.List(kA, pc.Fn());
    b.Allow(kA, upTo);
    check(!b.MayDownload(kA, a, 10), "a mark older than the file's own lets nothing through");
    const uint32_t revision = b.Revision();
    b.Announced(kA, a, 10);
    check(b.Revision() == revision, "a name repeated changes nothing");
    b.Clear();
    check(b.Records() == 0 && !b.MayDownload(kA, c, 10) && b.Revision() != revision, "the connection's end empties the book");
}

void TestBound(Checker& check) {
    OfferBook b;
    Pc pc;
    for (uint16_t n = 0; n < OfferBook::kRecordsMax; ++n) b.Announced(kA, Mk(n), 10);
    check(!b.Announced(kA, Mk(5000), 10) && b.Records() == OfferBook::kRecordsMax,
          "with every record named, a new file is not taken");
    b.Asked(kA, Mk(7));
    b.Unnamed(kA, Mk(7));
    b.Unnamed(kA, Mk(3));
    check(b.Announced(kA, Mk(5000), 10) && b.Records() == OfferBook::kRecordsMax, "else the oldest unnamed record goes");
    check(b.MayDownload(kA, Mk(7), 10), "and the newer unnamed one stays, with its yes");
}

// A yes to the listed files, then a window over more of them: the rule's mark says what the book allows.
void TestLater(Checker& check) {
    namespace AR = coop::content_policy::answer_rule;
    OfferBook b;
    Pc pc;
    const auto apply = [&b](const AR::Applied& x) {   // as the module does with the policy's mark
        if (x.mark == AR::Mark::Allow) b.Allow(kA, b.Mark());
        if (x.mark == AR::Mark::Deny) b.Deny(kA);
    };
    const auto covered = [&b](uint16_t from, uint16_t to) {
        int n = 0;
        for (uint16_t i = from; i <= to; ++i) n += b.MayDownload(kA, Mk(i), 10);
        return n;
    };
    for (uint16_t n = 1; n <= 3; ++n) b.Announced(kA, Mk(n), 10);
    b.List(kA, pc.Fn());
    b.Allow(kA, b.Mark());
    check(b.Untold(kA, pc.Fn()) == 0, "listed and allowed: nothing left to tell");
    {
        OfferBook left;   // a window listed it and got no yes
        left.Announced(kA, Mk(1), 10);
        left.List(kA, pc.Fn());
        check(left.Untold(kA, pc.Fn()) == 0 && left.Pending(kA, pc.Fn()) == 1, "listed and left waiting: nothing left to tell");
    }
    for (uint16_t n = 4; n <= 5; ++n) b.Announced(kA, Mk(n), 10);
    check(b.Untold(kA, pc.Fn()) == 2, "two named since the list: both are to be told");
    b.Tell(kA, pc.Fn());
    check(b.Untold(kA, pc.Fn()) == 0 && b.Pending(kA, pc.Fn()) == 2, "told: nothing left to tell, both still wait for a yes");
    b.WorldChange();
    for (uint16_t n = 1; n <= 5; ++n) b.Announced(kA, Mk(n), 10);
    check(b.Untold(kA, pc.Fn()) == 0 && b.Pending(kA, pc.Fn()) == 2, "named again in a new world: told before, still waiting");
    b.List(kA, pc.Fn());
    const AR::Applied notNow = AR::Apply({AR::Answer::Yes, false, AR::Answer::Unasked}, {AR::Answer::No, false},
                                         AR::Button::NotNow, false, false);
    apply(notNow);
    check(b.Mark() == 7 && covered(1, 3) == 3 && covered(4, 5) == 0 && b.Pending(kA, pc.Fn()) == 2,
          "Not now over later files: what was covered stays covered, the later ones still wait");
    b.List(kA, pc.Fn());   // the window reopened by hand
    apply(AR::Apply(notNow.next, {AR::Answer::Yes, false}, AR::Button::Download, false, false));
    check(covered(1, 5) == 5, "then Download on it covers them all");
}

// A kind that may download the listed files alone.
void TestListed(Checker& check) {
    Client c;
    const Id a = Mk(1), other = Mk(2);
    c.t.Need(kA, a, kSize);
    c.t.Need(kA, other, kSize);
    c.Pump(kShowListed);
    check(c.wants.empty(), "a listed kind asks for nothing nobody allowed");
    c.allowed = {a};
    c.Pump(kShowListed);
    check(c.wants.empty(), "asleep, the table does not ask what may be downloaded");
    c.t.Wake();
    c.Pump(kShowListed);
    check(c.wants.size() == 1 && c.wants[0].id == a, "woken, it asks for the allowed file alone");
    check(c.Whole(a) && c.t.Outstanding() == 1, "and its stream is admitted");
    c.Land(kShowListed);

    Client disk;
    disk.Keep(a);
    disk.t.Need(kA, a, kSize);
    disk.Pump(kShowListed);
    check(disk.reads.size() == 1 && disk.wants.empty(), "a kept file is read, allowed or not");
    check(disk.Done(FetchTable::ReadEnd::Miss) && disk.t.Missed(kA, a), "a missed read is remembered");
    disk.now += FetchTable::kRetryMs;
    disk.Pump(kShowListed);
    check(disk.reads.size() == 1 && disk.wants.empty(), "a file nobody allowed is read again after a miss, not asked for");
}

}  // namespace

void TestBook(Checker& check) {
    TestAnswers(check);
    TestNames(check);
    TestBound(check);
    TestLater(check);
    TestListed(check);
}

}  // namespace coop::content_fetch::selftest
