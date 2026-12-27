// coop/dev/sleep_events_drill_wake.cpp -- see coop/dev/sleep_events_drill.h. The host's wake arm (w1-w6, host and one
// guest) and the alone arm (a host with no guest).

#include "sleep_events_drill_detail.h"

#include "coop/net/protocol.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_drive_host.h"
#include "coop/props/prop_element_tracker.h"
#include "coop/world/sleep_events.h"

#include "ue_wrap/actors/sleep.h"
#include "ue_wrap/actors/sleep_event_actors.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/log.h"

#include <utility>
#include <vector>

namespace coop::dev::sleep_events_drill::detail {
namespace {

namespace SE  = coop::sleep_events;
namespace SEA = ue_wrap::sleep_event_actors;
namespace SLP = ue_wrap::sleep;
namespace PDH = coop::prop_drive_host;

constexpr float kMovedCm = 30.f;  // a bed this far from where it stood was moved

struct BedAt {
    ue_wrap::CachedObjRef bed;
    ue_wrap::FVector      at;
};

ue_wrap::FVector   g_e1{}, g_e2{}, g_e3{};  // the three bed events' places, by the host's start
std::vector<BedAt> g_beds;                  // where every bed stood before a wake
SE::DevCounts      g_base{};
Rest               g_hostRest;              // the host's own rest, at w6 and alone
uint32_t           g_movedEid = 0;          // the moved bed's element id
uint32_t           g_ended[32]{};           // element ids whose drive rows sent their End
uint32_t           g_endedCount = 0;

void OnRowEnd(uint32_t eid, uint32_t) {
    g_ended[g_endedCount % 32] = eid;
    ++g_endedCount;
}

// Before a wake: one bed may be moved twice, and an End of its first move says nothing of the second.
void ForgetEnds() {
    for (uint32_t& e : g_ended) e = 0;
    g_endedCount = 0;
}

bool RowEnded(uint32_t eid) {
    for (uint32_t e : g_ended)
        if (e == eid) return true;
    return false;
}

void SnapshotBeds() {
    g_beds.clear();
    for (void* bed : SLP::Beds()) {
        BedAt b{};
        b.bed.Set(bed);
        if (LocationOf(bed, b.at)) g_beds.push_back(std::move(b));
    }
}

// The first bed standing elsewhere than at the snapshot, or null.
void* MovedBed(float* byCm) {
    for (const BedAt& b : g_beds) {
        void* const bed = b.bed.Get();
        ue_wrap::FVector now{};
        if (!bed || !LocationOf(bed, now) || DistanceCm(now, b.at) <= kMovedCm) continue;
        if (byCm) *byCm = DistanceCm(now, b.at);
        return bed;
    }
    return nullptr;
}

// The moved bed is on the drive stream: its element id, to wait for its End. False when it has no row.
bool OnTheStream(void* bed) {
    if (!PDH::IsDriven(bed)) return false;
    g_movedEid = static_cast<uint32_t>(coop::prop_element_tracker::GetPropElementIdForActor(bed));
    return true;
}

bool Places(void* me) {
    ue_wrap::FVector at{};
    if (!LocationOf(me, at)) {
        Invalid("the host's body does not read");
        return false;
    }
    g_e1 = ue_wrap::FVector{at.X + 400.f, at.Y, at.Z};
    g_e2 = ue_wrap::FVector{at.X + 400.f, at.Y + 500.f, at.Z};
    g_e3 = ue_wrap::FVector{at.X + 400.f, at.Y - 500.f, at.Z};
    return true;
}

// w1-w3: the join's refusal, a death asleep, a wake.
void DeathAndWakeLegs(const SE::DevCounts& c) {
    switch (Step()) {
    case 0: {
        void* const me = Me();
        if (!me) return;
        if (!NoGuestYet() || !Places(me) || !StandBedEvent(g_e1)) return;
        return Go(1, "slot 1 in the world", kJoinBoundMs);
    }
    case 1:
        if (!MayStart(1)) return;
        Tell(1, Word::kReady);
        return Go(2, "slot 1's word of the join's copy");
    case 2:
        if (!Took(Word::kCopyRefused, 1)) return;
        Fact("w1: slot 1's copy was refused");
        Tell(1, Word::kSleep);
        return Go(3, "slot 1's sleep");
    case 3:
        if (Took(Word::kSlept, 1)) Go(4, "slot 1 resting here");
        return;
    case 4:
        if (!Resting(1)) return;
        g_base = c;
        Tell(1, Word::kKill);
        return Go(5, "the lane's take of the death's end of the rest");
    case 5:
        if (c.wakesJudged == g_base.wakesJudged) return;
        if (c.wakesOwed != g_base.wakesOwed) return Fail("a death asleep was owed a wake");
        if (!SEA::FirstBedEvent()) return Fail("a death asleep used the bed event up");
        Fact("w2: a death asleep owed no wake, and the bed event stands");
        return Go(6, "slot 1's revive");
    case 6:
        if (!Took(Word::kRevived, 1)) return;
        Tell(1, Word::kSleep);
        return Go(7, "slot 1's second sleep");
    case 7:
        if (Took(Word::kSlept, 1)) Go(8, "slot 1 resting here again");
        return;
    case 8:
        if (!Resting(1)) return;
        SnapshotBeds();
        ForgetEnds();
        PDH::SetEndListener(&OnRowEnd);
        g_base = c;
        Tell(1, Word::kWake);
        return Go(9, "the lane's take of slot 1's wake");
    default:
        return;
    }
}

// w3-w6: the run, the slept-in bed, the bedless rest, the host's own wake.
void BedLegs(const SE::DevCounts& c) {
    switch (Step()) {
    case 9: {
        if (c.wakesJudged == g_base.wakesJudged) return;
        if (c.wakeEventsRun == g_base.wakeEventsRun) return Fail("slot 1 woke and no wake event ran for it");
        if (SEA::FirstBedEvent()) return Fail("the bed event ran and still stands");
        void* const bed = MovedBed(nullptr);
        if (!bed) return Fail("the bed event ran and no bed moved");
        if (!OnTheStream(bed)) return Fail("the moved bed has no drive row");
        Fact("w3: the bed event ran, and the slept-in bed moved onto the stream (eid=%u)", g_movedEid);
        return Go(10, "slot 1's body at the event's place and the bed's End");
    }
    case 10:
        if (!StandsAt(PuppetBody(1), SentTo(g_e1)) || !RowEnded(g_movedEid)) return;
        TellPlace(1, g_e1);
        Tell(1, Word::kCheckOwnBed);
        return Go(11, "slot 1's word of its own bed");
    case 11:
        if (!Took(Word::kBedHere, 1)) return;
        Fact("w4: slot 1's own bed stands at the event's place");
        if (!StandBedEvent(g_e2)) return;
        Tell(1, Word::kRestNoBed);
        return Go(12, "slot 1's rest in no bed");
    case 12:
        if (Took(Word::kSlept, 1)) Go(13, "slot 1 resting here, in no bed");
        return;
    case 13:
        if (!Resting(1)) return;
        SnapshotBeds();
        g_base = c;
        Tell(1, Word::kWake);
        return Go(14, "the lane's take of slot 1's wake from no bed");
    case 14: {
        if (c.wakesJudged == g_base.wakesJudged) return;
        if (c.wakeEventsRun == g_base.wakeEventsRun) return Fail("slot 1 woke from no bed and no wake event ran for it");
        float byCm = 0.f;
        if (MovedBed(&byCm)) return Fail("a bed moved %.0f cm for a rest in no bed", byCm);
        return Go(15, "slot 1's body at the second event's place");
    }
    case 15:
        if (!StandsAt(PuppetBody(1), SentTo(g_e2))) return;
        Fact("w5: slot 1 landed, and no bed of the world moved");
        if (!StandBedEvent(g_e3) || !g_hostRest.Start(Me())) return;
        return Go(16, "the host's walk to a bed");
    case 16:
        if (g_hostRest.Tick(false) == 1) Go(17, "the host's sleep");
        return;
    case 17: {
        if (!SLP::IsSleeping()) return;
        ForgetEnds();
        GmCall(L"wakeup");
        void* const bed = g_hostRest.bed.Get();
        if (!bed) return Invalid("the host's bed does not read after its wake");
        if (!OnTheStream(bed)) return Fail("no drive row for the bed the host's own wake moved");
        Fact("w6: the host woke, and its bed is on the stream (eid=%u)", g_movedEid);
        return Go(18, "the host's bed's End");
    }
    case 18:
        if (SEA::FirstBedEvent() || !RowEnded(g_movedEid)) return;
        TellPlace(1, g_e3);
        Tell(1, Word::kCheckAnyBed);
        return Go(19, "slot 1's word of the host's bed");
    case 19:
        if (!Took(Word::kBedHere, 1)) return;
        return Pass("a copy refused at the join, a death owed no wake, a wake ran the bed event and moved the slept-in bed "
                    "on both screens, a rest in no bed moved none, and the host's own wake moved its bed on both");
    default:
        return;
    }
}

}  // namespace

void WakeTick() {
    const SE::DevCounts c = SE::DevRead();
    if (Step() < 9) DeathAndWakeLegs(c);
    else BedLegs(c);
}

void AloneTick() {
    void* const me = Me();
    if (!me) return;
    switch (Step()) {
    case 0:
        if (!NoGuestYet() || !Places(me) || !StandBedEvent(g_e1) || !g_hostRest.Start(me)) return;
        return Go(1, "the host's walk to a bed");
    case 1:
        if (g_hostRest.Tick(false) == 1) Go(2, "the host's sleep");
        return;
    case 2:
        if (!SLP::IsSleeping()) return;
        GmCall(L"wakeup");
        return Go(3, "the wake's end");
    case 3: {
        if (!NoGuestYet()) return;
        const SE::DevCounts c = SE::DevRead();
        if (SEA::FirstBedEvent()) return Fail("the bed event still stands after the host's own wake");
        if (!StandsAt(me, SentTo(g_e1))) return Fail("the host did not land at the bed event after its wake");
        if (c.wakesJudged || c.wakesOwed || c.wakeEventsRun || c.bedsCoasted || c.dreamerEdges || c.claimsReceived)
            return Fail("the lane counted for a host alone (judged %u, run %u, beds %u)", c.wakesJudged, c.wakeEventsRun,
                        c.bedsCoasted);
        return Pass("a host alone slept, woke and lived the bed event, and the lane counted nothing");
    }
    default:
        return;
    }
}

void WakeReset() {
    g_hostRest.Cancel();
}

}  // namespace coop::dev::sleep_events_drill::detail
