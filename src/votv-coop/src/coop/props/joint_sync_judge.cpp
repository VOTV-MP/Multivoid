// coop/props/joint_sync_judge.cpp -- the host's judge of a client's joint asks: a weld, a strut and a glue point. See
// coop/props/joint_sync.h.
//
// Each ask waits in its sender's queue (one per kind, in the sender's PerSlotState, so it clears with the occupant) and is
// served one head a frame at the lane's budget, as coop/props/wire_sync_judge does. The judge checks the sender is alive,
// that the props the ask names are here, and that the place it acts at lies within the sender's reach
// (IntentTarget::ForClientIntent): a sender with no body here yet waits at its queue head, every other miss refuses. A
// strut's ask also needs the strut maker in the sender's hand, a glue point's the bottle. The host runs the verb inside
// the asker's requester-feedback scope, and its result reaches every peer by the lane's own words (WeldBorn, the strut's
// PropSpawn and GstTie, GlueBorn). A refusal is counted by reason, said once per sender per kRefusalSayMs, and answered with the game's
// use_deny where the asker could not foresee it. Nothing of the asker's needs putting back: its weld was taken down at
// the gate, its strut never spawned and its glue point was taken away, so the host's state (no joint) is already its
// copy's.

#include "joint_sync_detail.h"

#include "coop/element/element.h"
#include "coop/element/intent_authority.h"
#include "coop/net/intent_queue.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"  // PerSlotState
#include "coop/props/actor_frame.h"
#include "coop/requester_feedback/requester_feedback.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"

#include <utility>

namespace coop::joint_sync {

namespace detail {
namespace {

namespace EL = coop::element;
namespace RF = coop::requester_feedback;
namespace AF = coop::actor_frame;

// The lane's reach: the use trace's length, mainPlayer's armLength, 200 by default; the authority adds the target's bounds
// and its allowance for a puppet's pose lagging its sender. A weld's B and a strut's B are where the release aimed, so
// they are within reach; its A was within reach at the press, which the host did not see.
constexpr float kReachUU = 200.f;
// A release is a few a second at the most from an honest sender: the bound is felt only by a stalled or flooding client,
// and past it an ask waits in its queue.
constexpr N::IntentBudget kBudget{4.0f, 4.0f};
// A bottle pressed along a prop leaves a point at each new touch: a few a second, more in a burst.
constexpr N::IntentBudget kGlueBudget{12.0f, 6.0f};
constexpr size_t kMaxPending = 16;
constexpr uint64_t kRefusalSayMs = 10000;

// One sender: its queued asks with their buckets, and the latches that clear with its occupant.
struct Slot {
    N::IntentQueue<N::WeldAskPayload> welds;
    N::IntentQueue<N::GstAskPayload> gsts;
    N::IntentQueue<N::GlueBornPayload> glues;
    uint64_t nextSayMs = 0;
    bool waitSaid = false;
};
coop::roster_ledger::PerSlotState<Slot> g_slots;

// A refusal: counted and said once per slot per kRefusalSayMs; use_deny for what the asker could not foresee.
void Refuse(uint8_t slot, Why why) {
    ++g_counts.refused;
    ++g_counts.why[static_cast<int>(why)];
    Slot& sl = g_slots[slot];
    const uint64_t now = N::NowMs();
    if (now >= sl.nextSayMs) {
        sl.nextSayMs = now + kRefusalSayMs;
        UE_LOGW("joint_sync: HOST slot %u's ask refused -- %s (#%u this session)", static_cast<unsigned>(slot), WhyName(why),
                g_counts.refused);
    }
    if (why == Why::OutOfReach || why == Why::NoPlace || why == Why::NotMade || why == Why::NoProp || why == Why::NoBottle)
        RF::Deny(*g_session, slot);
}

// The reach verdict of a place the ask names: Ok, a wait (NoBody), or the refusal it is.
enum class Reach : uint8_t { Ok, Wait, Refused };
Reach ReachOf(const EL::IntentSubject& s, uint8_t slot) {
    if (s.outcome == EL::IntentOutcome::NoBody) {
        Slot& sl = g_slots[slot];
        if (!sl.waitSaid) {
            sl.waitSaid = true;
            UE_LOGI("joint_sync: HOST slot %u's asks wait: the host has no body for it yet", static_cast<unsigned>(slot));
        }
        return Reach::Wait;
    }
    if (s || JudgeOff()) return Reach::Ok;
    Refuse(slot, s.outcome == EL::IntentOutcome::NoTarget ? Why::NoPlace : Why::OutOfReach);
    return Reach::Refused;
}

EL::IntentTarget TargetFor(uint8_t slot) { return EL::IntentTarget::ForClientIntent(*g_session, slot, kReachUU); }

bool IsDead(uint8_t slot) { return coop::players::Registry::Get().LifeOf(slot) == coop::players::PuppetLife::Dead; }

// The reach of a place on prop `eid`, in its frame.
Reach PlaceReach(uint8_t slot, uint32_t eid, const float (&rel)[3]) {
    void* const prop = Prop(eid);
    ue_wrap::FVector at{};
    if (!prop || !AF::ToWorld(prop, rel, at)) {
        Refuse(slot, prop ? Why::NoPlace : Why::NoProp);
        return Reach::Refused;
    }
    return ReachOf(TargetFor(slot).AuthorizeSegment(at, at), slot);
}

// Each Execute answers false to keep the ask at its sender's queue head (no body to measure from yet), true when it ran
// or was refused.
bool ExecuteWeld(uint8_t slot, const N::WeldAskPayload& p) {
    if (IsDead(slot)) return Refuse(slot, Why::Dead), true;
    if (!Prop(p.eidA) || !Prop(p.eidB)) return Refuse(slot, Why::NoProp), true;
    const Reach r = PlaceReach(slot, p.eidB, p.relB);
    if (r != Reach::Ok) return r == Reach::Refused;
    void* weld = nullptr;
    {
        RF::Scope scope(slot, 0);
        weld = HostWeld(p);
    }
    if (!weld) return Refuse(slot, Why::NotMade), true;
    N::WeldBornPayload b{};
    b.asker = slot;
    b.nonce = p.nonce;
    b.eidA = p.eidA;
    b.eidB = p.eidB;
    for (int i = 0; i < 3; ++i) {
        b.relA[i] = p.relA[i];
        b.relB[i] = p.relB[i];
    }
    SendWeld(weld, b);
    UE_LOGI("joint_sync: HOST slot %u's weld %u of eid %u to eid %u made", static_cast<unsigned>(slot), p.nonce, p.eidA, p.eidB);
    return true;
}

bool ExecuteGst(uint8_t slot, const N::GstAskPayload& p) {
    if (IsDead(slot)) return Refuse(slot, Why::Dead), true;
    if (!coop::hand_item::HeldClassIsA(slot, kMakerClass) && !JudgeOff()) return Refuse(slot, Why::NoMaker), true;
    if ((p.eidA && !Prop(p.eidA)) || (p.eidB && !Prop(p.eidB))) return Refuse(slot, Why::NoProp), true;
    const ue_wrap::FVector b{p.locB[0], p.locB[1], p.locB[2]};   // end B's place in the world, where the release aimed
    const Reach r = ReachOf(TargetFor(slot).AuthorizeSegment(b, b), slot);
    if (r != Reach::Ok) return r == Reach::Refused;
    bool made = false;
    {
        RF::Scope scope(slot, 0);
        made = HostStrut(p);
    }
    if (!made) return Refuse(slot, Why::NotMade), true;
    UE_LOGI("joint_sync: HOST slot %u's strut from eid %u to eid %u made", static_cast<unsigned>(slot), p.eidA, p.eidB);
    return true;
}

bool ExecuteGlue(uint8_t slot, const N::GlueBornPayload& p) {
    if (IsDead(slot)) return Refuse(slot, Why::Dead), true;
    if (!Prop(p.eid)) return Refuse(slot, Why::NoProp), true;
    if (!coop::hand_item::HeldClassIsA(slot, kBottleClass) && !JudgeOff()) return Refuse(slot, Why::NoBottle), true;
    const Reach r = PlaceReach(slot, p.eid, p.rel);
    if (r != Reach::Ok) return r == Reach::Refused;
    bool made = false;
    {
        RF::Scope scope(slot, 0);
        made = HostGlue(p);
    }
    if (!made) return Refuse(slot, Why::NotMade), true;
    return true;
}

template <class T, class Fn>
void Serve(uint8_t slot, Slot& sl, N::IntentQueue<T>& q, Fn&& exec, const N::IntentBudget& budget = kBudget) {
    q.Serve(budget, N::NowMs, [&](const T& p) {
        if (!exec(slot, p)) return N::Served::Wait;   // a wait runs nothing: no token spent
        sl.waitSaid = false;
        return N::Served::Done;
    });
}

}  // namespace

void QueueWeld(uint8_t slot, const N::WeldAskPayload& p) {
    N::WeldAskPayload copy = p;
    if (!g_slots[slot].welds.Push(std::move(copy), kMaxPending)) Refuse(slot, Why::QueueFull);
}

void QueueGst(uint8_t slot, const N::GstAskPayload& p) {
    N::GstAskPayload copy = p;
    if (!g_slots[slot].gsts.Push(std::move(copy), kMaxPending)) Refuse(slot, Why::QueueFull);
}

void QueueGlue(uint8_t slot, const N::GlueBornPayload& p) {
    N::GlueBornPayload copy = p;
    if (!g_slots[slot].glues.Push(std::move(copy), kMaxPending)) Refuse(slot, Why::QueueFull);
}

void RefuseAtDoor(uint8_t slot, Why why) { Refuse(slot, why); }

uint32_t Queued() {
    size_t n = 0;
    for (uint8_t slot = 1; slot < N::kMaxPeers; ++slot) {
        const Slot& sl = g_slots[slot];
        n += sl.welds.size() + sl.gsts.size() + sl.glues.size();
    }
    return static_cast<uint32_t>(n);
}

void JudgeTick() {
    for (uint8_t slot = 1; slot < N::kMaxPeers; ++slot) {
        Slot& sl = g_slots[slot];
        Serve(slot, sl, sl.welds, ExecuteWeld);
        Serve(slot, sl, sl.gsts, ExecuteGst);
        Serve(slot, sl, sl.glues, ExecuteGlue, kGlueBudget);
    }
}

}  // namespace detail
}  // namespace coop::joint_sync
