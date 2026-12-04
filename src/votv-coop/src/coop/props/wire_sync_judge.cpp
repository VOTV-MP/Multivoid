// coop/props/wire_sync_judge.cpp -- the host's judge of a client's wire asks: a drawn wire, a cut, a spark, a held spark, a
// button press and a switch flip. See coop/props/wire_sync.h.
//
// Each ask waits in its sender's queue (one per kind, in the sender's PerSlotState, so it clears with the occupant) and is
// served one head a frame at the lane's budget, as coop/props/prop_switch_sync does. The judge checks the sender is alive,
// that the target resolves and is of the kind the ask names, and that it lies within the sender's reach
// (IntentTarget::ForClientIntent): a sender with no body here yet waits at its queue head, every other miss refuses. A
// spark's ask also needs the spark in the sender's hand. The host runs the verb inside the asker's requester-feedback scope,
// and its result reaches every peer by the lane's own words (WireBorn, WireCut, WireSwitchState, WirePower). A refusal is
// counted by reason, said once per sender per kRefusalSayMs, answered with the host's state where the asker's copy holds one
// (a switch's state, a wire the host no longer has), and with the game's use_deny where the asker could not foresee it.

#include "wire_sync_detail.h"

#include "coop/element/element.h"
#include "coop/element/intent_authority.h"
#include "coop/element/registry.h"
#include "coop/net/intent_queue.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"  // PerSlotState
#include "coop/requester_feedback/requester_feedback.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"

#include <utility>

namespace coop::wire_sync {

namespace detail {
namespace {

namespace EL = coop::element;
namespace RF = coop::requester_feedback;

// The lane's reach: the use trace's length, mainPlayer's armLength, 200 by default; the authority adds the target's bounds
// and its allowance for a puppet's pose lagging its sender. A wire is drawn at the release's aim, so its second end is
// the one within reach; the first was within reach at the press, which the host did not see.
constexpr float kReachUU = 200.f;
// A click, a release or a flip is a few a second at the most from an honest sender: the bound is felt only by a stalled
// or flooding client, and past it an ask waits in its queue.
constexpr N::IntentBudget kBudget{6.0f, 6.0f};
constexpr size_t kMaxPending = 16;
constexpr uint64_t kRefusalSayMs = 10000;

// One sender: its queued asks with their buckets, its held spark, and the latches that clear with its occupant.
struct Slot {
    N::IntentQueue<N::WireAskPayload> asks;
    N::IntentQueue<N::WireCutPayload> cuts;
    N::IntentQueue<N::WirePulsePayload> pulses;
    N::WirePulsePayload hold{};
    bool holding = false;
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
        UE_LOGW("wire_sync: HOST slot %u's ask refused -- %s (#%u this session)", static_cast<unsigned>(slot), WhyName(why),
                g_counts.refused);
    }
    if (why == Why::OutOfReach || why == Why::NoPlace || why == Why::NotMade || why == Why::NotRun || why == Why::NoSpark)
        RF::Deny(*g_session, slot);
}

// The reach verdict of an actor the ask named: Ok, a wait (NoBody), or the refusal it is.
enum class Reach : uint8_t { Ok, Wait, Refused };
Reach ReachOf(const EL::IntentSubject& s, uint8_t slot) {
    if (s.outcome == EL::IntentOutcome::NoBody) {
        Slot& sl = g_slots[slot];
        if (!sl.waitSaid) {
            sl.waitSaid = true;
            UE_LOGI("wire_sync: HOST slot %u's asks wait: the host has no body for it yet", static_cast<unsigned>(slot));
        }
        return Reach::Wait;
    }
    if (s || JudgeOff()) return Reach::Ok;
    Refuse(slot, s.outcome == EL::IntentOutcome::NoTarget ? Why::NoPlace : Why::OutOfReach);
    return Reach::Refused;
}

EL::IntentTarget TargetFor(uint8_t slot) { return EL::IntentTarget::ForClientIntent(*g_session, slot, kReachUU); }

bool IsDead(uint8_t slot) { return coop::players::Registry::Get().LifeOf(slot) == coop::players::PuppetLife::Dead; }

// The actor an end names, and its reach. NoEnd for an end not here.
Reach EndReach(uint8_t slot, const N::WireEnd& e) {
    void* const actor = EndActor(e);
    if (!actor) {
        Refuse(slot, Why::NoEnd);
        return Reach::Refused;
    }
    return ReachOf(TargetFor(slot).Authorize(actor), slot);
}

// Each Execute answers false to keep the ask at its sender's queue head (no body to measure from yet), true when it ran
// or was refused.
bool ExecuteAsk(uint8_t slot, const N::WireAskPayload& p) {
    if (IsDead(slot)) return Refuse(slot, Why::Dead), true;
    if (!EndActor(p.a)) return Refuse(slot, Why::NoEnd), true;
    const Reach r = EndReach(slot, p.b);
    if (r != Reach::Ok) return r == Reach::Refused;
    void* wire = nullptr;
    {
        RF::Scope scope(slot, 0);
        wire = MakeWire(p.a, p.b);
    }
    if (!wire) return Refuse(slot, Why::NotMade), true;
    ++g_counts.pulses;
    HostRecord(wire, p.a, p.b, slot, p.nonce);
    return true;
}

bool ExecuteCut(uint8_t slot, const N::WireCutPayload& p) {
    if (IsDead(slot)) return Refuse(slot, Why::Dead), true;
    const std::string key = KeyText(p.key);
    void* const wire = FindWire(key);
    if (!wire) {
        Refuse(slot, Why::NoWire);
        HostCut(key, slot);   // the host's state: the asker's copy of a wire the host no longer has goes too
        ++g_counts.answered;
        return true;
    }
    const Reach r = ReachOf(TargetFor(slot).Authorize(wire), slot);
    if (r != Reach::Ok) return r == Reach::Refused;
    HostCut(key, -1);
    Destroy(wire);
    UE_LOGI("wire_sync: HOST slot %u cut wire %s", static_cast<unsigned>(slot), key.c_str());
    return true;
}

// A switch's ask refused: the asker's copy is put back by the host's state.
void AnswerSwitch(uint8_t slot, void* sw) {
    if (sw && SendSwitch(sw, slot)) ++g_counts.answered;
}

bool ExecutePulse(uint8_t slot, const N::WirePulsePayload& p) {
    Slot& sl = g_slots[slot];
    if (p.mode == N::kWirePulseLetGo) {   // ends a hold: no target, nothing to judge
        sl.holding = false;
        return true;
    }
    void* const prop = EL::LiveActorOfType(static_cast<EL::ElementId>(p.eid), EL::ElementType::Prop);
    if (IsDead(slot)) {
        Refuse(slot, Why::Dead);
        if (p.mode == N::kWirePulseSwitch) AnswerSwitch(slot, IsA(prop, kSwitchClass) ? prop : nullptr);
        return true;
    }
    if (p.mode == N::kWirePulseButton || p.mode == N::kWirePulseSwitch) {
        const bool button = p.mode == N::kWirePulseButton;
        const EL::IntentSubject s = TargetFor(slot).Resolve(static_cast<EL::ElementId>(p.eid), EL::ElementType::Prop);
        if (s.outcome == EL::IntentOutcome::NoBody) return ReachOf(s, slot) == Reach::Refused;
        if (!s.actor) return Refuse(slot, Why::NoTarget), true;
        if (!IsA(s.actor, button ? kButtonClass : kSwitchClass) && !JudgeOff()) return Refuse(slot, Why::WrongKind), true;
        if (ReachOf(s, slot) != Reach::Ok) {
            if (!button) AnswerSwitch(slot, s.actor);
            return true;
        }
        bool cur = false;
        if (!button && SwitchActive(s.actor, cur) && cur == (p.on != 0)) {
            AnswerSwitch(slot, s.actor);   // nothing to flip: the asker's copy takes the host's
            return true;
        }
        {
            RF::Scope scope(slot, 0);
            ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(s.actor), L"actionOptionIndex"));
            if (f.valid() && f.Set<uint8_t>(L"action", button ? kButtonAction : kSwitchAction)) ue_wrap::Call(s.actor, f);
        }
        bool after = false;
        if (!button && (!SwitchActive(s.actor, after) || after == cur)) {
            Refuse(slot, Why::NotRun);
            AnswerSwitch(slot, s.actor);
            return true;
        }
        if (++g_counts.pulses <= 8)
            UE_LOGI("wire_sync: HOST slot %u's %s of eid %u run", static_cast<unsigned>(slot), button ? "button press" : "switch flip",
                    p.eid);
        return true;
    }
    // A spark: once on a wire or a part, or held there.
    void* const target = PulseTarget(p);
    if (!target) return Refuse(slot, KeyText(p.key).empty() ? Why::NoTarget : Why::NoWire), true;
    if (!coop::hand_item::HeldClassIsA(slot, kSparkClass) && !JudgeOff()) return Refuse(slot, Why::NoSpark), true;
    const Reach r = ReachOf(TargetFor(slot).Authorize(target), slot);
    if (r != Reach::Ok) return r == Reach::Refused;
    if (p.mode == N::kWirePulseHold) {
        sl.hold = p;
        sl.holding = true;
    } else {
        if (IsWire(target)) RunPass(target);
        else RunPart(target);
    }
    if (++g_counts.pulses <= 8)
        UE_LOGI("wire_sync: HOST slot %u's spark %s", static_cast<unsigned>(slot), p.mode == N::kWirePulseHold ? "held" : "run");
    return true;
}

// A held spark runs each frame, as the spark's own tick does on `rmbac`, until its let-go or its holder's death, its
// target's loss or a hand that no longer holds a spark: the hand's own announcement, read here.
void RunHolds() {
    for (uint8_t slot = 1; slot < N::kMaxPeers; ++slot) {
        Slot& sl = g_slots[slot];
        if (!sl.holding) continue;
        void* const target = PulseTarget(sl.hold);
        if (!target || IsDead(slot) || !coop::hand_item::HeldClassIsA(slot, kSparkClass)) {
            sl.holding = false;
            continue;
        }
        if (IsWire(target)) RunPass(target);
        else RunPart(target);
    }
}

template <class T, class Fn>
void Serve(uint8_t slot, Slot& sl, N::IntentQueue<T>& q, Fn&& exec) {
    q.Serve(kBudget, N::NowMs, [&](const T& p) {
        if (!exec(slot, p)) return N::Served::Wait;   // a wait runs nothing: no token spent
        sl.waitSaid = false;
        return N::Served::Done;
    });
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

void QueuePulse(uint8_t slot, const N::WirePulsePayload& p) {
    N::WirePulsePayload copy = p;
    if (!g_slots[slot].pulses.Push(std::move(copy), kMaxPending)) Refuse(slot, Why::QueueFull);
}

void RefuseAtDoor(uint8_t slot, Why why) { Refuse(slot, why); }

uint32_t Queued() {
    size_t n = 0;
    for (uint8_t slot = 1; slot < N::kMaxPeers; ++slot) {
        const Slot& sl = g_slots[slot];
        n += sl.asks.size() + sl.cuts.size() + sl.pulses.size();
    }
    return static_cast<uint32_t>(n);
}

void JudgeTick() {
    for (uint8_t slot = 1; slot < N::kMaxPeers; ++slot) {
        Slot& sl = g_slots[slot];
        Serve(slot, sl, sl.asks, ExecuteAsk);
        Serve(slot, sl, sl.cuts, ExecuteCut);
        Serve(slot, sl, sl.pulses, ExecutePulse);
    }
    RunHolds();
}

}  // namespace detail
}  // namespace coop::wire_sync
