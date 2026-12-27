// coop/dev/sleep_events_drill_dream.cpp -- see coop/dev/sleep_events_drill.h. The host's dream arm (d1-d4, host and one
// guest).

#include "sleep_events_drill_detail.h"

#include "coop/world/sleep_events.h"

#include "ue_wrap/actors/sleep.h"
#include "ue_wrap/actors/sleep_event_actors.h"

namespace coop::dev::sleep_events_drill::detail {
namespace {

namespace SE  = coop::sleep_events;
namespace SEA = ue_wrap::sleep_event_actors;
namespace SLP = ue_wrap::sleep;

SE::DevCounts g_base{};

bool DreamerStands() {
    SEA::Dreamer d;
    return SEA::FirstDreamer(d);
}

// The fixture by the host's own player.
bool StandDreamer() {
    ue_wrap::FVector at{};
    if (!LocationOf(Me(), at) || !Spawn(L"dreamer_dreambase_C", at)) {
        Invalid("a dreamer_dreambase_C did not spawn");
        return false;
    }
    Fact("a dreamer stands (read %d)", DreamerStands() ? 1 : 0);
    return true;
}

}  // namespace

void DreamTick() {
    if (!Me()) return;
    const SE::DevCounts c = SE::DevRead();
    switch (Step()) {
    case 0:  // the dreamer stands before the guest is connected, so only the join's replay can tell it
        if (!NoGuestYet() || !StandDreamer()) return;
        return Go(1, "slot 1 in the world", kJoinBoundMs);
    case 1:
        if (!MayStart(1)) return;
        Tell(1, Word::kReady);
        return Go(2, "slot 1's word of the join's replay");
    case 2:  // the first dreamer born beside no guest is the one the host dreams
        if (!Took(Word::kDreamerHeld, 1)) return;
        Fact("d1: slot 1 was told the waiting dreamer by the join");
        g_base = c;
        if (!SLP::BeginNightmare()) return Invalid("the host's own nightmare did not begin");
        return Go(3, "the lane's read of the dreamed dreamer's end");
    case 3:
        if (DreamerStands() || c.dreamerEdges == g_base.dreamerEdges) return;
        GmCall(L"leaveDream");
        Tell(1, Word::kHostDreamt);
        return Go(4, "slot 1's word that the dreamer is gone");
    case 4:
        if (!Took(Word::kGoneHeld, 1)) return;
        Fact("d2: the host dreamed it, and slot 1 was told it is gone");
        g_base = c;
        if (!StandDreamer()) return;
        return Go(5, "the lane's read of the new dreamer");
    case 5:  // the claim's word follows the lane's own state on the ordered stream
        if (c.dreamerEdges == g_base.dreamerEdges) return;
        g_base = c;
        Tell(1, Word::kClaimAwake);
        return Go(6, "slot 1's claim sent awake");
    case 6:
        if (Took(Word::kClaimed, 1)) Go(7, "the host's judge of the claim sent awake");
        return;
    case 7:
        if (c.claimsTaken + c.claimsRefused == g_base.claimsTaken + g_base.claimsRefused) return;
        if (c.claimsTaken != g_base.claimsTaken || !DreamerStands())
            return Fail("the host took an awake client's claim: its dreamer ended");
        Fact("d3: a claim sent awake was refused, and the dreamer stands");
        g_base = c;
        Tell(1, Word::kDreamNow);
        return Go(8, "slot 1's dream");
    case 8:
        if (Took(Word::kDreamt, 1)) Go(9, "the host's judge of the dream's claim");
        return;
    case 9:
        // The claim goes ahead of the guest's word on the ordered stream: with the word here and no claim, none was sent.
        if (c.claimsReceived == g_base.claimsReceived)
            return Fail("slot 1's word came, and no claim of the host's dreamer came before it");
        if (c.claimsTaken + c.claimsRefused == g_base.claimsTaken + g_base.claimsRefused) return;
        if (c.claimsTaken == g_base.claimsTaken) return Fail("the host refused slot 1's claim of its dream");
        if (DreamerStands()) return Fail("the host took slot 1's claim, and a dreamer still waits");
        return Pass("the join told the waiting dreamer, the host's dreaming it was told, a claim sent awake was refused, "
                    "and slot 1 dreamed the host's dreamer, which ended");
    default:
        return;
    }
}

}  // namespace coop::dev::sleep_events_drill::detail
