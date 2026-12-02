// coop/world/fuse_tower_host.cpp -- see coop/world/fuse_tower_host.h.

#include "coop/world/fuse_tower_host.h"

#include "coop/element/intent_authority.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/hand_spend.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"
#include "coop/world/fuse_tower_kind.h"
#include "coop/world/fuse_tower_ops.h"
#include "coop/world/fuse_tower_rows.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"  // TryGetActorLocation

#include <chrono>
#include <cstdint>
#include <deque>

namespace coop::fuse_tower_ops {
namespace {

namespace FK = coop::fuse_tower_kind;
namespace EL = coop::element;
using coop::net::FuseTowerPayload;

static_assert(sizeof(FuseTowerPayload::ack) / sizeof(uint16_t) == coop::net::kMaxPeers &&
                  sizeof(FuseTowerPayload::refused) / sizeof(uint16_t) == coop::net::kMaxPeers,
              "FuseTowerPayload's acknowledgements hold one slot per peer");

// A slot's ops wait, in arrival order, while the towers have not resolved, their sender has no body here yet (a
// joiner's first pose follows its world-ready by seconds) or an insert's spend has not arrived (its destroy rides
// the Default lane); each is taken as refused once it has waited this long (coop/world/power_grid's bound).
constexpr uint64_t kWaitMs = 10000;
// A lights-out puzzle is pressed a few times a second; a sender's ops run at this rate, the rest waiting their turn.
constexpr coop::net::IntentBudget kOpBudget{8.0f, 8.0f};
// A spend waits for its insert's claim; a player's inserts come seconds apart, so a few a slot cover any that race.
constexpr int kSpendsPerSlot = 4;
// The class a tower's insert takes, as the hand lane announces a hand item of it (hand_item compares without case).
constexpr const wchar_t* kFuseClass = L"prop_fuse_C";

uint64_t NowMs() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

// The tower kind of an op, which HostOffer has admitted.
FK::Kind KindOf(const FuseTowerPayload& p) { return static_cast<FK::Kind>(p.kind); }

coop::roster_ledger::PerSlotState<uint16_t> g_ack;
// A slot's refused claim seqs, oldest first. The rows carry one refused seq for a slot, so each is told in an answer
// of its own and popped once that answer's send was taken (RefusedTold). Its cap, the op queue's, holds every claim a
// client keeps unanswered.
constexpr size_t kRefusedCap = kMaxQueued + 1;
static_assert(kRefusedCap >= kMaxUnansweredClaims, "the refused queue holds every claim a client keeps unanswered");
struct RefusedFifo {
    uint16_t seq[kRefusedCap] = {};
    uint8_t  head = 0, count = 0;
    uint16_t At(size_t i) const { return seq[(head + i) % kRefusedCap]; }
};
coop::roster_ledger::PerSlotState<RefusedFifo> g_refused;
coop::roster_ledger::PerSlotState<bool> g_overfullWarned;  // a sender past the claim bound, said once per occupant
// An insert the sender's hand paid for is judged as it arrives (PaidByHand) and carried with the entry, so the drain
// never reads the hand again.
struct Waiting { FuseTowerPayload p; uint64_t arrivedMs; bool handPaid = false; };
std::deque<Waiting> g_waiting[coop::net::kMaxPeers];
coop::net::IntentBucket g_rate[coop::net::kMaxPeers];
// A spend at the tower (kind, id); tower -1 is an empty place.
struct Spend { int32_t tower = -1; FK::Kind kind = FK::Kind::Coordinate; uint64_t ms = 0; };
struct Spends { Spend ring[kSpendsPerSlot]; uint8_t next = 0; };
coop::roster_ledger::PerSlotState<Spends> g_spends;
uint64_t g_taken = 0, g_refusedCount = 0, g_refunds = 0, g_queuesFull = 0, g_outOfReach = 0, g_staleSeqs = 0;


// The newest spend `slot` made at the tower (kind, id), burnt. False when there is none.
bool TakeSpend(uint8_t slot, FK::Kind kind, int32_t id) {
    Spends& sp = g_spends[slot];
    Spend* newest = nullptr;
    for (Spend& e : sp.ring)
        if (e.tower == id && e.kind == kind && (!newest || e.ms > newest->ms)) newest = &e;
    if (!newest) return false;
    *newest = Spend{};
    return true;
}

// A refused insert's fuse, given back where its inserter stands (above the tower's fuses when the body is unread);
// the host's spawn watcher gives it to every peer.
void Refund(uint8_t slot, FK::Kind kind, void* tower) {
    ue_wrap::FVector at{};
    coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(slot);
    void* body = rp ? rp->GetActor() : nullptr;
    bool placed = body && ue_wrap::engine::TryGetActorLocation(body, at);
    if (!placed && FK::PartLocation(kind, tower, coop::net::kFuseTowerOpPull, 0, at)) {
        at.Z += 80.f;
        placed = true;
    }
    void* fuse = placed ? FK::SpawnFuse(at) : nullptr;
    if (fuse) ++g_refunds;
    UE_LOGW("fuse_tower: slot %u's refused insert refunded -- %s", slot,
            fuse ? "a fuse spawned where it stands" : "NOT spawned (the fuse is lost)");
}

// A counted insert that did not run is given back: the hand paid for it as it arrived (handPaid) or a world spend did,
// whether its queue is refused or its sender left. An entry refused before it took a place was never counted.
void RefundCounted(uint8_t slot, const Waiting& w) {
    if (w.p.op != coop::net::kFuseTowerOpInsert) return;
    const bool world = TakeSpend(slot, KindOf(w.p), w.p.tower);
    if (!w.handPaid && !world) return;
    if (void* tower = FK::Find(KindOf(w.p), w.p.tower)) Refund(slot, KindOf(w.p), tower);
}

// The kinds of fault in an op the host drops or refuses: each is warned once per slot, however many ops carry it
// (the totals are in the session-end line). The first five are the receive boundary's and no client sends them.
enum class Fault : uint8_t { Op, Kind, OpKind, Stale, Dead, NoTower, Button, Fuse, NoPart, Reach, Unread, Rule, NoUse,
                             Count };
static_assert(static_cast<int>(Fault::Count) <= 16, "a slot's faults seen are one 16-bit mask");
coop::roster_ledger::PerSlotState<uint16_t> g_faultsSeen;

bool FirstOfFault(Fault f, uint8_t slot) {
    uint16_t& seen = g_faultsSeen[slot];
    const auto bit = static_cast<uint16_t>(1u << static_cast<int>(f));
    if (seen & bit) return false;
    seen = static_cast<uint16_t>(seen | bit);
    return true;
}

bool IsUse(uint8_t op) {
    return op == coop::net::kFuseTowerOpButton || op == coop::net::kFuseTowerOpLever ||
           op == coop::net::kFuseTowerOpRetract || op == coop::net::kFuseTowerOpReset;
}

// A claim refused to `slot`: its seq joins the queue its answers drain. An honest client never has more claims
// unanswered than the queue holds (its own gate stops at kMaxUnansweredClaims); a full queue means a sender past
// that bound, whose further refusals are not queued, so the queue never overruns.
void PushRefused(uint8_t slot, uint16_t seq) {
    RefusedFifo& f = g_refused[slot];
    if (f.count >= kRefusedCap) {
        if (!g_overfullWarned[slot]) {
            g_overfullWarned[slot] = true;
            UE_LOGW("fuse_tower: slot %u has more refused claims unanswered than any client keeps -- the rest go "
                    "unanswered", slot);
        }
        return;
    }
    f.seq[(f.head + f.count) % kRefusedCap] = seq;
    ++f.count;
}

// A refused op: counted, warned once per kind of fault per slot, a claim queued for its answer, a spent fuse given
// back, and the answer owed to the sender alone (the rows carry no news for the others).
void Refused(uint8_t sender, const FuseTowerPayload& p, const char* refusal, Fault why,
             const EL::IntentSubject& reach, bool spent, void* tower) {
    ++g_refusedCount;
    if (why == Fault::Reach) ++g_outOfReach;
    if (FirstOfFault(why, sender))
        UE_LOGW("fuse_tower: host refused slot %u's %s of tower %d (seq %u) -- %s (%.0f uu, allowed %.0f); "
                "the rest of this kind from this slot are counted, not said", sender, OpName(p.op), p.tower, p.seq,
                refusal, reach.distUU, reach.reachUU);
    if (IsClaim(p.op)) PushRefused(sender, p.seq);
    if (spent) Refund(sender, KindOf(p), tower);
    coop::fuse_tower_rows::HostAnswerOwed(sender);
}

// Whether the fuse in the sender's hand paid for this insert, judged as the request arrives: the hold it was sent from,
// if the hand lane still owes it, is applied first, then hand_spend counts the use. The result goes with the entry, so
// a request that waits in the queue behind an earlier one is not judged against a hand that has emptied or moved on.
// A request Spend never counted is the client's loss: the host cannot see its inventory, so it refunds only what it
// counted. An honest client reaches that only by a same-tick swap of two identical items (no new hold generation) or by
// outrunning the hand lane's budget and its debt (ApplyOwedNow).
// The two easiest difficulties spend no fuse.
bool PaidByHand(coop::net::Session& session, uint8_t sender, const FuseTowerPayload& p) {
    if (p.op != coop::net::kFuseTowerOpInsert || FK::EasyInsert()) return false;
    coop::hand_item::ApplyOwedNow(session, sender);
    if (!coop::hand_spend::Spend(sender, kFuseClass, 1)) return false;
    UE_LOGI("fuse_tower: slot %u's insert of tower %d is paid by the fuse its hand held", sender, p.tower);
    return true;
}

enum class Take : uint8_t { Done, Wait };

Take HostTakeOp(coop::net::Session* s, const Waiting& wt, uint8_t sender) {
    const FuseTowerPayload& p = wt.p;
    const bool waited = NowMs() - wt.arrivedMs >= kWaitMs;
    const FK::Kind kind = KindOf(p);
    if (!FK::Resolved(kind) && !waited) return Take::Wait;
    // A stale seq never comes from an honest client: the ordered reliable lane delivers each once. PaidByHand has counted
    // one for a forged duplicate, whose use is its sender's own.
    if (!SeqAfter(p.seq, g_ack[sender])) {
        ++g_staleSeqs;
        if (FirstOfFault(Fault::Stale, sender))
            UE_LOGW("fuse_tower: host dropped slot %u's %s seq %u (last taken %u); the rest of this kind from this "
                    "slot are counted, not said", sender, OpName(p.op), p.seq, g_ack[sender]);
        return Take::Done;
    }
    // A dead sender's act is refused as the other intent lanes refuse it (coop/player/players_registry LifeOf).
    const bool dead = coop::players::Registry::Get().LifeOf(sender) == coop::players::PuppetLife::Dead;
    void* tower = FK::Find(kind, p.tower);
    ue_wrap::FVector at{};
    const bool located = tower && FK::PartLocation(kind, tower, p.op, p.index, at);
    EL::IntentSubject reach{};
    if (located) reach = EL::IntentTarget::ForClientIntent(*s, sender, kTowerReachUU).AuthorizeSegment(at, at);
    if (located && reach.outcome == EL::IntentOutcome::NoBody && !waited) return Take::Wait;
    // Above the two easiest difficulties an insert rests on the fuse its own game spent: the one its sender's hand held,
    // judged as the request arrived (wt.handPaid, coop/player/hand_spend; its destroy never leaves the client), or a
    // world fuse the host saw destroyed beside this tower, else the destroy's wait. Taken here, whatever the outcome,
    // so one spend answers one insert. On the two easiest the game spends none and the host runs the insert itself.
    const bool easyInsert = p.op == coop::net::kFuseTowerOpInsert && FK::EasyInsert();
    const bool needSpend = located && p.op == coop::net::kFuseTowerOpInsert && !easyInsert;
    bool spent = wt.handPaid;
    if (needSpend) {
        // A hand-paid insert burns the world spend beside it too: one fuse, one credit.
        const bool world = TakeSpend(sender, kind, p.tower);
        spent = spent || world;
        if (!spent && !waited && !dead) return Take::Wait;
    }
    FK::View st;
    const bool viewed = tower && FK::ReadView(kind, tower, st);
    // The first reason found, in this order: the sender, the tower, the part, the reach, then the tower's own gates
    // on its copy. A button or a fuse the copy does not have is a fault of its own kind.
    const char* refusal = nullptr;
    Fault why = Fault::Rule;
    auto refuse = [&](const char* reason, Fault f) {
        if (!refusal) { refusal = reason; why = f; }
    };
    if (dead) refuse("its sender is dead", Fault::Dead);
    if (!tower) refuse("no tower of that id", Fault::NoTower);
    if (viewed && p.op == coop::net::kFuseTowerOpButton && p.index >= st.lightCount)
        refuse("that button is outside the puzzle", Fault::Button);
    if (viewed && IsClaim(p.op) && p.index >= st.fuseCount)
        refuse("that fuse is outside the tower's fuses", Fault::Fuse);
    if (!located) refuse("that part is not there", Fault::NoPart);
    if (!reach) refuse(EL::OutcomeName(reach.outcome), Fault::Reach);
    if (!viewed) refuse("the tower does not read", Fault::Unread);
    if (!refusal && p.op == coop::net::kFuseTowerOpPull) {
        refuse(FK::CanPull(kind, tower, st, p.index), Fault::Rule);
    } else if (!refusal && p.op == coop::net::kFuseTowerOpInsert) {
        if (needSpend && !spent) refuse("no fuse of the inserter's was spent at it", Fault::Rule);
        else refuse(FK::CanInsert(kind, tower, st, p.index), Fault::Rule);
    } else if (!refusal && IsUse(p.op)) {
        refuse(FK::CanUse(kind, tower, p.op), Fault::Rule);
    }
    g_ack[sender] = p.seq;
    if (refusal) {
        Refused(sender, p, refusal, why, reach, spent, tower);
        return Take::Done;
    }
    coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(sender);
    void* puppet = rp ? rp->GetActor() : nullptr;
    switch (p.op) {
    case coop::net::kFuseTowerOpButton:
    case coop::net::kFuseTowerOpLever:
    case coop::net::kFuseTowerOpRetract:
    case coop::net::kFuseTowerOpReset:
        // The tower's own use, its gates checked on the host's copy above; one that did not run is no taken op.
        if (!FK::Use(kind, tower, puppet, p.op, p.index)) {
            Refused(sender, p, "the tower's use did not run", Fault::NoUse, reach, false, tower);
            return Take::Done;
        }
        break;
    case coop::net::kFuseTowerOpPull:
        FK::TakePull(kind, tower, p.index);
        break;
    case coop::net::kFuseTowerOpInsert:
        if (easyInsert) FK::TakeEasyInsert(kind, tower, p.index);
        else FK::TakeInsert(kind, tower, p.index);
        break;
    default: break;
    }
    ++g_taken;
    UE_LOGI("fuse_tower: host took slot %u's %s of tower %d (index %u, seq %u)", sender, OpName(p.op), p.tower,
            p.index, p.seq);
    coop::fuse_tower_rows::HostSendNow();
    return Take::Done;
}

}  // namespace

// A client's destroy this host applies: a good fuse its sender spent within reach of a tower's fuses is a spend
// there, judged from the host's puppet of the sender with the lane's own reach.
void HostOnDestroyHeard(coop::net::Session* s, int senderSlot, void* actor) {
    if (!s || s->role() != coop::net::Role::Host) return;
    if (senderSlot <= 0 || senderSlot >= coop::net::kMaxPeers || !FK::IsFuse(actor)) return;
    const auto sender = static_cast<uint8_t>(senderSlot);
    FK::Tower towers[coop::net::kFuseTowers];
    const int32_t n = FK::ReadAll(towers, coop::net::kFuseTowers);
    const EL::IntentTarget target = EL::IntentTarget::ForClientIntent(*s, sender, kTowerReachUU);
    for (int32_t i = 0; i < n; ++i) {
        ue_wrap::FVector at{};
        if (!FK::PartLocation(towers[i].kind, towers[i].obj, coop::net::kFuseTowerOpPull, 0, at)) continue;
        const EL::IntentSubject reach = target.AuthorizeSegment(at, at);
        if (!reach) continue;
        Spends& sp = g_spends[sender];
        sp.ring[sp.next] = {towers[i].id, towers[i].kind, NowMs()};
        sp.next = static_cast<uint8_t>((sp.next + 1) % kSpendsPerSlot);
        UE_LOGI("fuse_tower: slot %u spent a fuse at tower %d (%.0f uu, allowed %.0f)", sender, towers[i].id,
                reach.distUU, reach.reachUU);
        return;
    }
}

void HostOffer(coop::net::Session* s, const FuseTowerPayload& p, uint8_t sender) {
    if (sender == 0 || sender >= coop::net::kMaxPeers || p.op == coop::net::kFuseTowerOpRows) return;
    // The receive boundary: an op no client sends is dropped here, with one warning for each kind of fault.
    const char* fault = nullptr;
    Fault which = Fault::Op;
    if (p.op > coop::net::kFuseTowerOpReset) {
        fault = "an op outside 1..6";
    } else if (p.kind >= coop::net::kFuseTowerKinds) {
        which = Fault::Kind;
        fault = "a tower kind that is neither tower";
    } else if ((p.op == coop::net::kFuseTowerOpRetract && p.kind == coop::net::kFuseTowerKindRadio) ||
               (p.op == coop::net::kFuseTowerOpReset && p.kind == coop::net::kFuseTowerKindCoordinate)) {
        which = Fault::OpKind;
        fault = "an op its tower kind does not have (the panel retract is the coordinate towers', the reset lever "
                "the radio tower's)";
    }
    if (fault) {
        if (FirstOfFault(which, sender)) UE_LOGW("fuse_tower: host dropped slot %u's op %u -- %s", sender, p.op, fault);
        return;
    }
    auto& q = g_waiting[sender];
    Waiting w{p, NowMs()};
    // The hand is read once, after the lane's own limit: when the op took a rate token, or a place in the queue below.
    bool judged = false;
    if (q.empty() && g_rate[sender].Take(kOpBudget, NowMs())) {
        w.handPaid = PaidByHand(*s, sender, p);
        judged = true;
        if (HostTakeOp(s, w, sender) == Take::Done) return;
        g_rate[sender].Refund(kOpBudget);  // a wait runs nothing
    }
    if (q.size() >= kMaxQueued) {
        // Every waiting op refused with the newest, in order: each claim is queued as refused, so a pull's fuse is
        // reaped, and an insert's spend is refunded. Its answers go to the sender alone, one a claim.
        const size_t n = q.size();
        q.push_back(w);
        for (const Waiting& r : q) {
            if (SeqAfter(r.p.seq, g_ack[sender])) g_ack[sender] = r.p.seq;
            if (!IsClaim(r.p.op)) continue;
            PushRefused(sender, r.p.seq);
            RefundCounted(sender, r);
        }
        q.clear();
        g_refusedCount += n + 1;
        if (++g_queuesFull <= 3 || g_queuesFull % 100 == 0)
            UE_LOGE("fuse_tower: host refused slot %u's %zu waiting ops and seq %u -- its queue is full", sender, n,
                    p.seq);
        coop::fuse_tower_rows::HostAnswerOwed(sender);
        return;
    }
    if (!judged) w.handPaid = PaidByHand(*s, sender, p);
    q.push_back(w);
}

void HostDrainWaiting(coop::net::Session* s) {
    for (uint8_t slot = 1; slot < coop::net::kMaxPeers; ++slot) {
        auto& q = g_waiting[slot];
        while (!q.empty() && g_rate[slot].Take(kOpBudget, NowMs())) {
            if (HostTakeOp(s, q.front(), slot) == Take::Wait) {
                g_rate[slot].Refund(kOpBudget);
                break;
            }
            q.pop_front();
        }
    }
}

// A slot with refused claims queued is acknowledged only below its oldest: a claim from it on, refused or taken, is
// told by the answers owed that slot, so its client does not drop one as taken meanwhile. The answer to `answerSlot`
// alone carries that oldest refused seq, and acknowledges up to the one before the next; every other entry, and a
// broadcast (-1), carries none, so only a per-slot answer ever pops.
void FillAcks(FuseTowerPayload& p, int answerSlot) {
    for (int i = 0; i < coop::net::kMaxPeers; ++i) {
        const RefusedFifo& f = g_refused[i];
        if (i == answerSlot && f.count) {
            p.refused[i] = f.At(0);
            p.ack[i] = f.count > 1 ? static_cast<uint16_t>(f.At(1) - 1) : g_ack[i];
        } else {
            p.refused[i] = 0;
            p.ack[i] = f.count ? static_cast<uint16_t>(f.At(0) - 1) : g_ack[i];
        }
    }
}

void RefusedTold(uint8_t slot) {
    if (slot >= coop::net::kMaxPeers) return;
    RefusedFifo& f = g_refused[slot];
    if (!f.count) return;
    f.head = static_cast<uint8_t>((f.head + 1) % kRefusedCap);
    --f.count;
}

bool RefusedPending(uint8_t slot) { return slot < coop::net::kMaxPeers && g_refused[slot].count != 0; }

void OnPeerLeft(uint8_t slot) {
    if (slot == 0 || slot >= coop::net::kMaxPeers) return;
    // The sender's waiting ops go with it, answered to no one; an insert the hand or a world spend paid for is given
    // back where its sender stood (above the tower's fuses when the body is gone).
    for (const Waiting& w : g_waiting[slot]) RefundCounted(slot, w);
    g_waiting[slot].clear();
    g_rate[slot].Reset();
}

uint64_t OpsRefused() { return g_refusedCount; }

HostCounts HostCountsNow() { return {g_taken, g_outOfReach, g_staleSeqs, g_refunds}; }

void HostSessionEnd() {
    for (auto& q : g_waiting) q.clear();
    for (auto& b : g_rate) b.Reset();
    for (int slot = 0; slot < g_spends.size(); ++slot) g_spends[slot] = Spends{};
    g_taken = g_refusedCount = g_refunds = g_queuesFull = g_outOfReach = g_staleSeqs = 0;
}

}  // namespace coop::fuse_tower_ops
