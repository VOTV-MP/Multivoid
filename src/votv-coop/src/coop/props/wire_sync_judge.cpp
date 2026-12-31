// coop/props/wire_sync_judge.cpp -- the host's judge of a client's wire asks: a drawn wire and a cut. See
// coop/props/wire_sync.h.
//
// Each ask waits in its sender's queue (one per kind, in the sender's PerSlotState, so it clears with the occupant) and is
// served one head a frame at the lane's budget, as coop/props/prop_switch_sync does. The judge checks that the sender is
// alive, that the wire or the ends resolve, that a draw's ends lie on their actors and its sender holds the wire tool (a
// cut needs none: it is the wire's own menu action), and the sender's reach (IntentTarget::ForClientIntent): a sender with
// no body here yet waits at its queue head, every other miss refuses. The host runs the verb inside the asker's
// requester-feedback scope, and its result reaches every peer by the lane's own words (WireBorn, WireCut). A refusal is
// counted by reason and said once per sender per kRefusalSayMs; a cut of a wire the host no longer has is answered with
// that cut, and every other but a field out of range with the game's use_deny.

#include "wire_sync_detail.h"

#include "coop/props/wire_sync_types.h"  // WhyName, defined here

#include "coop/element/intent_authority.h"
#include "coop/net/intent_queue.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/hand_history.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"  // PerSlotState
#include "coop/props/actor_frame.h"
#include "coop/requester_feedback/requester_feedback.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"

#include <cmath>
#include <utility>

namespace coop::wire_sync {

const char* WhyName(Why w) {
    switch (w) {
    case Why::Dead:       return "the sender is dead";
    case Why::QueueFull:  return "the sender's queue is full";
    case Why::BadField:   return "a field is out of its range";
    case Why::NoEnd:      return "a wire's end names nothing here";
    case Why::NoTool:     return "the sender's hand holds no wire tool";
    case Why::NoWire:     return "no wire answers to the key";
    case Why::OutOfReach: return "the target is out of the sender's reach";
    case Why::NoPlace:    return "the target's place does not read, so its reach cannot be measured";
    case Why::Outside:    return "an end lies outside its actor's bounds";
    case Why::NotMade:    return "the wire's own attach took it down";
    case Why::Count:      break;
    }
    return "?";
}

}  // namespace coop::wire_sync

namespace coop::wire_sync::detail {
namespace {

namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace RF = coop::requester_feedback;

// The lane's reach: the use trace's length, mainPlayer's armLength, 200 by default; the authority adds its allowance for a
// puppet's pose lagging its sender. A wire is drawn at the release's aim, so its second end's place is the one within reach; the first was within reach at the press, which the host did not see, and it keeps no distance
// bound: the game's tool has none, and the player walks between the press and the release.
constexpr float kReachUU = 200.f;
// An end lies on its actor: the hit is on a colliding part, and the pad is for a copy's pose that is not quite the drawer's.
constexpr float kBoundsPadCm = 50.f;
// The hand a draw needs: the wire tool in the sender's hand, or put away within build_place's window for a tool whose act
// may still be in flight.
constexpr const wchar_t* kWireTool = L"prop_wire_C";
constexpr uint64_t kToolWindowMs = 10000;
// A release or a cut is a few a second at the most from an honest sender: the bound is felt only by a stalled or flooding
// client, and past it an ask waits in its queue.
constexpr N::IntentBudget kBudget{6.0f, 6.0f};
constexpr size_t kMaxPending = 16;
constexpr uint64_t kRefusalSayMs = 10000;

// One sender: its queued asks with their buckets, and the latch that clears with its occupant.
struct Slot {
    N::IntentQueue<N::WireAskPayload> asks;
    N::IntentQueue<N::WireCutPayload> cuts;
    uint64_t nextSayMs = 0;
};
coop::roster_ledger::PerSlotState<Slot> g_slots;

void Refuse(uint8_t slot, Why why) {
    ++g_counts.refused;
    ++g_counts.why[static_cast<int>(why)];
    Slot& sl = g_slots[slot];
    const uint64_t now = N::NowMs();
    if (now >= sl.nextSayMs) {
        sl.nextSayMs = now + kRefusalSayMs;
        UE_LOGW("wire_sync: HOST slot %u's ask refused -- %s (#%u this session)", static_cast<unsigned>(slot), WhyName(why),
                g_counts.refused);
    }
    // The asker hears every refusal it could not foresee. A field out of range is no honest asker's, and a cut of a wire
    // the host no longer has is answered with the cut.
    if (why != Why::BadField && why != Why::NoWire) RF::Deny(*g_session, slot);
}

// The world place of an end on its actor, which must lie within the actor's colliding bounds and kBoundsPadCm; false with
// the refusal in `why`.
bool PlaceOf(const N::WireEnd& e, void* actor, ue_wrap::FVector& at, Why& why) {
    ue_wrap::FVector origin{}, extent{};
    why = Why::NoPlace;
    if (!coop::actor_frame::ToWorld(actor, e.rel, at) || !E::GetActorBounds(actor, /*onlyColliding=*/true, origin, extent))
        return false;
    if (extent.X == 0.f && extent.Y == 0.f && extent.Z == 0.f && !E::TryGetActorLocation(actor, origin)) return false;
    why = Why::Outside;
    return std::fabs(at.X - origin.X) <= extent.X + kBoundsPadCm && std::fabs(at.Y - origin.Y) <= extent.Y + kBoundsPadCm &&
           std::fabs(at.Z - origin.Z) <= extent.Z + kBoundsPadCm;
}

// The sender's reach to what its ask named: Ok, a wait (no body yet), or the refusal it is.
enum class Reach : uint8_t { Ok, Wait, Refused };
Reach Verdict(uint8_t slot, const EL::IntentSubject& s) {
    if (s.outcome == EL::IntentOutcome::NoBody) return Reach::Wait;
    if (s || Red("judge")) return Reach::Ok;
    Refuse(slot, s.outcome == EL::IntentOutcome::NoTarget ? Why::NoPlace : Why::OutOfReach);
    return Reach::Refused;
}
Reach ReachOf(uint8_t slot, void* actor) {
    return Verdict(slot, EL::IntentTarget::ForClientIntent(*g_session, slot, kReachUU).Authorize(actor));
}
// The reach to a place: the end of a wire is drawn where the release aimed, not at the actor's centre.
Reach ReachTo(uint8_t slot, const ue_wrap::FVector& at) {
    return Verdict(slot, EL::IntentTarget::ForClientIntent(*g_session, slot, kReachUU).AuthorizeSegment(at, at));
}

bool IsDead(uint8_t slot) { return coop::players::Registry::Get().LifeOf(slot) == coop::players::PuppetLife::Dead; }

N::Served Refused(uint8_t slot, Why why) {
    Refuse(slot, why);
    return N::Served::Done;
}

N::Served ServeAsk(uint8_t slot, const N::WireAskPayload& p) {
    if (IsDead(slot)) return Refused(slot, Why::Dead);
    void* const first = EndActor(p.a);
    void* const last = EndActor(p.b);
    if (!first || !last) return Refused(slot, Why::NoEnd);
    ue_wrap::FVector from{}, to{};
    Why why{};
    if (!PlaceOf(p.a, first, from, why) || !PlaceOf(p.b, last, to, why)) return Refused(slot, why);
    if (!coop::hand_history::HeldWithin(slot, kWireTool, kToolWindowMs, N::NowMs())) return Refused(slot, Why::NoTool);
    const Reach r = ReachTo(slot, to);
    if (r != Reach::Ok) return r == Reach::Wait ? N::Served::Wait : N::Served::Done;
    void* wire = nullptr;
    {
        RF::Scope scope(slot, 0);
        wire = MakeWire(p.a, p.b);
    }
    if (!wire) return Refused(slot, Why::NotMade);
    HostRecord(wire, p.a, p.b);
    return N::Served::Done;
}

N::Served ServeCut(uint8_t slot, const N::WireCutPayload& p) {
    if (IsDead(slot)) return Refused(slot, Why::Dead);
    const std::string key = KeyText(p.key);
    void* const wire = FindWire(key);
    if (!wire) {
        HostCut(key, slot);  // the asker's copy of a wire the host no longer has goes too
        return Refused(slot, Why::NoWire);
    }
    const Reach r = ReachOf(slot, wire);
    if (r != Reach::Ok) return r == Reach::Wait ? N::Served::Wait : N::Served::Done;
    HostCut(key, -1);
    Destroy(wire);
    return N::Served::Done;
}

}  // namespace

void QueueAsk(uint8_t slot, const N::WireAskPayload& p) {
    N::WireAskPayload copy = p;
    if (!g_slots[slot].asks.Push(std::move(copy), kMaxPending)) Refuse(slot, Why::QueueFull);
}

void QueueCut(uint8_t slot, const N::WireCutPayload& p) {
    N::WireCutPayload copy = p;
    if (!g_slots[slot].cuts.Push(std::move(copy), kMaxPending)) Refuse(slot, Why::QueueFull);
}

void RefuseAtDoor(uint8_t slot, Why why) { Refuse(slot, why); }

void JudgeTick() {
    for (uint8_t slot = 1; slot < N::kMaxPeers; ++slot) {
        Slot& sl = g_slots[slot];
        sl.asks.Serve(kBudget, N::NowMs, [slot](const N::WireAskPayload& p) { return ServeAsk(slot, p); });
        sl.cuts.Serve(kBudget, N::NowMs, [slot](const N::WireCutPayload& p) { return ServeCut(slot, p); });
    }
}

}  // namespace coop::wire_sync::detail
