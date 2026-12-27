// coop/dev/sleep_events_drill_two.cpp -- see coop/dev/sleep_events_drill.h. The host's two arm (t1-t3, host and two
// guests).

#include "sleep_events_drill_detail.h"

#include "coop/net/session.h"
#include "coop/world/sleep_events.h"

#include "ue_wrap/actors/sleep.h"
#include "ue_wrap/actors/sleep_event_actors.h"
#include "ue_wrap/actors/vitals.h"

namespace coop::dev::sleep_events_drill::detail {
namespace {

namespace SE  = coop::sleep_events;
namespace SEA = ue_wrap::sleep_event_actors;
namespace SLP = ue_wrap::sleep;
namespace V   = ue_wrap::vitals;

SE::DevCounts    g_base{};
ue_wrap::FVector g_pillow{};
bool             g_copy1 = false, g_copy2 = false;

}  // namespace

void TwoTick() {
    void* const me = Me();
    if (!me) return;
    const SE::DevCounts c = SE::DevRead();
    switch (Step()) {
    case 0: {
        ue_wrap::FVector at{};
        if (!NoGuestYet()) return;
        if (!SEA::TreehousePillowAt(g_pillow)) return Invalid("no treehouse pillow stands in this world");
        if (!LocationOf(me, at)) return Invalid("the host's body does not read");
        const ue_wrap::FVector ev{at.X + 400.f, at.Y, at.Z};
        if (!Spawn(L"event_arirTreehouseSleep_C", ev)) return Invalid("the treehouse sleep did not spawn");
        Fact("a treehouse sleep stands");
        return Go(1, "two guests in the world", kJoinBoundMs);
    }
    case 1:
        if (!MayStart(1) || !MayStart(2)) return;
        Tell(1, Word::kReady);
        Tell(2, Word::kReady);
        return Go(2, "both guests' word of the join's copy");
    case 2:
        g_copy1 = g_copy1 || Took(Word::kCopyRefused, 1);
        g_copy2 = g_copy2 || Took(Word::kCopyRefused, 2);
        if (!g_copy1 || !g_copy2) return;
        Fact("t1: both guests' copies were refused");
        Tell(2, Word::kSleep);
        return Go(3, "slot 2's sleep");
    case 3:
        if (Took(Word::kSlept, 2)) Go(4, "slot 2 resting here");
        return;
    case 4:
        if (!Resting(2)) return;
        g_base = c;
        if (!Sess()->Kick(2, coop::net::EndReason::KickedByHost, "the sleep events drill's guest leaves asleep"))
            return Invalid("slot 2 could not be made to leave");
        return Go(5, "the lane's take of the leaver's rest end");
    case 5:
        if (c.wakesJudged == g_base.wakesJudged) return;
        if (c.wakesOwed != g_base.wakesOwed) return Fail("a leave asleep was owed a wake");
        if (!SEA::FirstTreehouseSleep()) return Fail("a leave asleep used the treehouse sleep up");
        Fact("t2: a leave asleep owed no wake, and the treehouse sleep stands");
        Tell(1, Word::kSleep);
        return Go(6, "slot 1's sleep");
    case 6:
        if (Took(Word::kSlept, 1)) Go(7, "slot 1 resting here");
        return;
    case 7:
        if (!Resting(1)) return;
        g_base = c;
        Tell(1, Word::kWake);
        return Go(8, "the lane's take of slot 1's wake");
    case 8:
        if (c.wakesJudged == g_base.wakesJudged) return;
        if (c.wakeEventsRun == g_base.wakeEventsRun) return Fail("slot 1 woke and no wake event ran for it");
        if (SEA::FirstTreehouseSleep()) return Fail("the treehouse sleep ran and still stands");
        return Go(9, "slot 1's body at the pillow");
    case 9:
        if (!StandsAt(PuppetBody(1), g_pillow)) return;
        Fact("t3: slot 1 woke on the pillow");
        V::Write(V::Field::Sleep, kNeed);
        if (!SLP::CallSleepBedless()) return Invalid("the host's rest in no bed did not run");
        return Go(10, "the host's rest");
    case 10:
        if (!SLP::IsSleeping()) return;
        GmCall(L"wakeup");
        return Go(11, "the host's wake's end");
    case 11:
        if (StandsAt(me, g_pillow)) return Fail("the host's wake after slot 1's ran the treehouse sleep a second time");
        return Pass("both copies refused, a leave asleep used nothing up, and one wake used the treehouse sleep once");
    default:
        return;
    }
}

}  // namespace coop::dev::sleep_events_drill::detail
