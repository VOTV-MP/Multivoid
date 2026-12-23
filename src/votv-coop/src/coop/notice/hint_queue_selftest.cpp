// coop/notice/hint_queue_selftest.cpp -- the un-gated selftest of the hint pacing (coop/notice/hint_queue.h): its arithmetic is
// pure, so each rule is driven against a clock the test moves and a recording emit. Run once per process (shape:
// coop/comms/chat_rich_selftest.cpp). The English catalogue answers: a lookup that misses returns its msgid.

#include "coop/notice/hint_queue.h"

#include "ue_wrap/core/log.h"

#include <string>
#include <vector>

namespace coop::hint_feed {
namespace {

struct Sink {
    std::vector<Row> rows;
    std::vector<Row> late;
    bool             show = true;
};

bool Take(void* ctx, const Row& row) {
    Sink& s = *static_cast<Sink*>(ctx);
    if (!s.show) return false;
    s.rows.push_back(row);
    return true;
}

void Overdue(void* ctx, const Row& row) { static_cast<Sink*>(ctx)->late.push_back(row); }

void Add(Queue& q, const char* text, Kind kind, const char* actor, uint64_t now, uint64_t delay = 0) {
    Style style;
    style.actor = actor;
    style.delayMs = delay;
    q.Add(text, kind, 0, style, now);
}

bool RunChecks() {
    int checks = 0, failed = 0;
    auto ok = [&](bool cond, const char* what) {
        ++checks;
        if (!cond) {
            ++failed;
            UE_LOGE("hint_queue selftest: FAIL -- %s", what);
        }
    };

    {   // Three joins inside the window are one row naming all three; nothing shows before the window is over.
        Queue q;
        Sink s;
        Add(q, "Ann joined the game", Kind::Join, "Ann", 0);
        Add(q, "Bob joined the game", Kind::Join, "Bob", 300);
        Add(q, "Cy joined the game", Kind::Join, "Cy", 600);
        q.Tick(900, &Take, &Overdue, &s);
        ok(s.rows.empty(), "a window still open shows nothing");
        q.Tick(1000, &Take, &Overdue, &s);
        ok(s.rows.size() == 1, "three joins in one window are one row");
        const std::string& t = s.rows.empty() ? std::string() : s.rows[0].text;
        ok(t.find("Ann") != std::string::npos && t.find("Bob") != std::string::npos && t.find("Cy") != std::string::npos,
           "the row names the three");
        ok(q.Tally().merged == 2, "two lines were folded into the first");
    }
    {   // A fourth name becomes a count; leavers are counted; a lone line keeps its own text.
        Queue q;
        Sink s;
        for (const char* n : {"A", "B", "C", "D"}) Add(q, "x", Kind::Join, n, 0);
        Add(q, "Ann left the game", Kind::Leave, "Ann", 0);
        Add(q, "Bob left the game", Kind::Leave, "Bob", 0);
        Add(q, "Cy left the game", Kind::Notice, "", 0);
        q.Tick(1000, &Take, &Overdue, &s);
        ok(s.rows.size() == 3, "a window per kind");
        bool four = false, two = false, solo = false;
        for (const Row& r : s.rows) {
            four = four || (r.kind == Kind::Join && r.text.find('4') != std::string::npos);
            two = two || (r.kind == Kind::Leave && r.text.find('2') != std::string::npos);
            solo = solo || r.text == "Cy left the game";
        }
        ok(four, "four joiners are a count");
        ok(two, "two leavers are a count");
        ok(solo, "a line without an actor keeps its text");
    }
    {   // A second line from the same actor is not a second player; one line stays as the caller wrote it.
        Queue q;
        Sink s;
        Add(q, "Ann joined the game", Kind::Join, "Ann", 0);
        Add(q, "Ann joined the game", Kind::Join, "Ann", 100);
        q.Tick(1000, &Take, &Overdue, &s);
        ok(s.rows.size() == 1 && s.rows[0].text == "Ann joined the game", "one actor twice is one line as said");
    }
    {   // No coalescing: every line its own row.
        QueueConfig cfg;
        cfg.windowMs = 0;
        Queue q(cfg);
        Sink s;
        Add(q, "Ann joined the game", Kind::Join, "Ann", 0);
        Add(q, "Bob joined the game", Kind::Join, "Bob", 0);
        Add(q, "Cy joined the game", Kind::Join, "Cy", 0);
        q.Tick(0, &Take, &Overdue, &s);
        ok(s.rows.size() == 3, "without a window three joins are three rows");
    }
    {   // Notice and Confirm lines are never merged and never deduped: each is its own row at once, whatever stands.
        Queue q;
        Sink s;
        Add(q, "Nameplate: shown", Kind::Notice, "", 0);
        Add(q, "Nameplate: hidden", Kind::Notice, "", 0);
        q.Tick(0, &Take, &Overdue, &s);
        ok(s.rows.size() == 2 && s.rows[0].text == "Nameplate: shown" && s.rows[1].text == "Nameplate: hidden" &&
               q.Tally().merged == 0,
           "two notice lines of one tick are two rows");
        Add(q, "Nameplate: shown", Kind::Notice, "", 100);
        q.Tick(100, &Take, &Overdue, &s);
        ok(s.rows.size() == 3 && q.Tally().deduped == 0, "the same notice text while its row stands is said again");
        Add(q, "Sold for 5 points", Kind::Confirm, "", 200);
        q.Tick(200, &Take, &Overdue, &s);
        ok(s.rows.size() == 3 && q.Waiting() == 1, "a confirmation is a row at once, under the cap");
        q.Tick(10100, &Take, &Overdue, &s);
        Add(q, "Sold for 5 points", Kind::Confirm, "", 10100);
        q.Tick(10100, &Take, &Overdue, &s);
        ok(s.rows.size() == 5 && q.Tally().deduped == 0, "identical confirmations are each a row");
    }
    {   // A peer that leaves and rejoins inside the old dedupe time: the second join is told.
        Queue q;
        Sink s;
        Add(q, "Ann joined the game", Kind::Join, "Ann", 0);
        q.Tick(1000, &Take, &Overdue, &s);
        Add(q, "Ann left the game", Kind::Leave, "Ann", 1500);
        q.Tick(2500, &Take, &Overdue, &s);
        Add(q, "Ann joined the game", Kind::Join, "Ann", 3000);
        q.Tick(4000, &Take, &Overdue, &s);
        ok(s.rows.size() == 3 && q.Tally().deduped == 0, "a rejoin after a leave is its own join row");
    }
    {   // A refusal and a host notice are raised at once, and the same text is not said again for five seconds only.
        Queue q;
        Sink s;
        Add(q, "Too far", Kind::Refusal, "", 0);
        Add(q, "Host is asleep", Kind::HostNotice, "", 0);
        q.Tick(0, &Take, &Overdue, &s);
        ok(s.rows.size() == 2, "a refusal and a host notice are not held in a window");
        Add(q, "Too far", Kind::Refusal, "", 4999);
        q.Tick(4999, &Take, &Overdue, &s);
        ok(s.rows.size() == 2 && q.Tally().deduped == 1, "the same refusal inside five seconds is not repeated");
        Add(q, "Too far", Kind::Refusal, "", 5000);
        q.Tick(5000, &Take, &Overdue, &s);
        ok(s.rows.size() == 3, "...and is said again at five seconds, while the first row still stands");
    }
    {   // The cap: five different kinds leave three standing and two waiting.
        QueueConfig cfg;
        cfg.lifeMs = 30000;
        Queue q(cfg);
        Sink s;
        Add(q, "a", Kind::Join, "", 0);
        Add(q, "b", Kind::Leave, "", 0);
        Add(q, "c", Kind::Notice, "", 0);
        Add(q, "d", Kind::Refusal, "", 0);
        Add(q, "e", Kind::HostNotice, "", 0);
        q.Tick(1000, &Take, &Overdue, &s);
        ok(q.Standing() == 3 && q.Waiting() == 2 && s.rows.size() == 3, "five lines: three stand, two wait");
    }
    {   // A wait past its bound: the two that found no place go to the late callback, never to the feed, and are counted.
        QueueConfig cfg;
        cfg.lifeMs = 30000;
        Queue q(cfg);
        Sink s;
        for (const char* text : {"a", "b", "c", "d", "e"}) Add(q, text, Kind::Notice, "", 0);
        q.Tick(1000, &Take, &Overdue, &s);
        q.Tick(10000, &Take, &Overdue, &s);
        ok(s.late.empty() && q.Waiting() == 2, "a row within its bound still waits");
        q.Tick(10001, &Take, &Overdue, &s);
        ok(s.late.size() == 2 && s.late[0].text == "d" && s.late[1].text == "e" && q.Tally().late == 2,
           "a wait past its bound goes to the late callback, oldest first, and is counted");
        ok(s.rows.size() == 3 && q.Waiting() == 0 && q.Standing() == 3, "...and never to the feed");
    }
    {   // A waiting row takes a place when one frees inside its bound.
        QueueConfig cfg;
        cfg.lifeMs = 4000;
        Queue q(cfg);
        Sink s;
        Add(q, "a", Kind::Join, "", 0);
        Add(q, "b", Kind::Leave, "", 0);
        Add(q, "c", Kind::Notice, "", 0);
        Add(q, "d", Kind::Refusal, "", 0);
        q.Tick(1000, &Take, &Overdue, &s);
        ok(q.Standing() == 3 && q.Waiting() == 1, "four lines: three stand, one waits");
        q.Tick(5000, &Take, &Overdue, &s);
        ok(s.rows.size() == 4 && q.Waiting() == 0, "the waiting row stood when a place freed");
    }
    {   // A delayed line is a row on the tick it is due, with no window of its own: exactly its delay.
        Queue q;
        Sink s;
        Add(q, "Joined Ann's game", Kind::Notice, "", 0, 5000);
        q.Tick(4999, &Take, &Overdue, &s);
        ok(s.rows.empty() && q.Waiting() == 0, "a delayed line is not in the feed before it is due");
        q.Tick(5000, &Take, &Overdue, &s);
        ok(s.rows.size() == 1, "...and shows on the tick it is due");
    }
    {   // Clear forgets a held window, a delayed line, a waiting row and a standing one.
        Queue q;
        Sink s;
        Add(q, "a", Kind::Join, "A", 0);
        Add(q, "b", Kind::Notice, "", 0, 5000);
        Add(q, "c", Kind::Notice, "", 0);
        Add(q, "d", Kind::Notice, "", 0);
        Add(q, "e", Kind::Notice, "", 0);
        Add(q, "f", Kind::Notice, "", 0);
        q.Tick(0, &Take, &Overdue, &s);
        ok(q.Standing() == 3 && q.Waiting() == 1, "three stand and one waits before the session ends");
        q.Clear();
        q.Tick(1000, &Take, &Overdue, &s);
        q.Tick(5000, &Take, &Overdue, &s);
        ok(q.Standing() == 0 && q.Waiting() == 0 && s.rows.size() == 3, "nothing held, delayed or waiting survives a Clear");
    }
    {   // A row the feed could not show is counted and not retried.
        Queue q;
        Sink s;
        s.show = false;
        Add(q, "a", Kind::Join, "", 0);
        q.Tick(1000, &Take, &Overdue, &s);
        ok(q.Tally().refused == 1 && q.Standing() == 0 && q.Waiting() == 0, "a refused row is counted and gone");
    }
    {   // Lines of one window at different levels show at the highest.
        Queue q;
        Sink s;
        q.Add("a", Kind::Join, 0, Style{}, 0);
        q.Add("b", Kind::Join, 2, Style{}, 100);
        q.Tick(1000, &Take, &Overdue, &s);
        ok(s.rows.size() == 1 && s.rows[0].level == 2 && s.rows[0].text == "a\nb", "one row, the highest level, both lines");
    }

    if (failed == 0) UE_LOGI("hint_queue selftest: ALL PASS (%d checks)", checks);
    else UE_LOGE("hint_queue selftest: %d/%d checks FAILED", failed, checks);
    return failed == 0;
}

}  // namespace

bool RunSelftest() {
    static const bool s_passed = RunChecks();
    return s_passed;
}

}  // namespace coop::hint_feed
