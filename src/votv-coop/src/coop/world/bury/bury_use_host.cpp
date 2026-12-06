// coop/world/bury/bury_use_host.cpp -- see coop/world/bury/bury_use_host.h.

#include "coop/world/bury/bury_use_host.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/registry.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/hand_carry.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"  // PerSlotState
#include "coop/props/remote_prop.h"     // IsDrivenBy: the sender's drive holds the ball
#include "coop/requester_feedback/requester_feedback.h"
#include "coop/world/bury/bury_dig_host.h"
#include "coop/world/bury/bury_hole_host.h"
#include "coop/world/bury/bury_use_wire.h"

#include "ue_wrap/actors/growing_plant.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/world/dirthole_use.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>
#include <wchar.h>

namespace coop::bury_use_host {
namespace {

namespace N  = coop::net;
namespace HC = coop::hand_carry;
namespace HH = coop::bury_hole_host;
namespace RF = coop::requester_feedback;
namespace SR = ue_wrap::save_record;
namespace DU = ue_wrap::dirthole_use;
namespace E  = ue_wrap::engine;
namespace OI = ue_wrap::object_index;
namespace R  = ue_wrap::reflection;
namespace PR = ue_wrap::prop;
namespace GP = ue_wrap::growing_plant;

// The reach of a use or a fill: 300 cm IN TOTAL from the sender's puppet, no pose pad on top (the game's own use reach is
// mainPlayer.armLength, 200 cm; the rest allows the host's copy of the sender to trail its body, as the dig's reach does).
constexpr float kReachUU = 300.f;
// A fill's ball must stand within the hole's box widened by this: a ball's own radius and the host's copy trailing the client's throw.
constexpr float kBoxTolUU = 25.f;
constexpr uint64_t kSayMs = 10000;      // a refusal is said once per sender per this
constexpr size_t kRunsPerTick = 2;       // uses run in one tick, over every sender
constexpr N::IntentBudget kAnswerBudget{4.f, 2.f};   // a sender's refusals: a flood of asks is answered a few a second
// A sender's asks, charged before anything is judged, as the dig's are: a use or a fill is one click, so an honest client's asks stay under
// 4 a second with a burst of 6. An ask past the bucket is dropped unanswered, counted and said once.
constexpr N::IntentBudget kAskBudget{6.f, 4.f};

struct Slot {
    uint64_t nextSayMs = 0;
    N::IntentBucket asks;
    N::IntentBucket answers;
    bool handSaid = false;   // the first use refused as "hand" has been said (RefuseHand)
};
coop::roster_ledger::PerSlotState<Slot> g_slots;

// A use whose tail has not completed. One per sender: a second use while one waits is Refused(busy).
struct Waiting {
    uint8_t slot;
    uint32_t requestId;
    uint32_t holeId;
    uint64_t arrivedMs;
    uint16_t chunksLeft;   // the chunks its tail may still bring: a record needs at most CarryMaxChunks
};
std::vector<Waiting> g_waiting;

// A use whose ask and tail are both here: it runs once the requester-feedback seams stand (RunJoined). A use with a held dirtball has no
// tail: `carriedEid`, non-zero, names the ball and `record` is empty.
struct Joined {
    Waiting w;
    SR::SaveRecord record;
    uint32_t carriedEid = 0;
};
std::vector<Joined> g_joined;

// A Consumed answer the link refused: the sender's item is destroyed only on this word, so it is sent again each tick, for
// bury_use_wire::kConsumedOwedMs; an ask waits bury_use_wire::kTailTtlMs for its tail.
struct Owed {
    uint8_t slot;
    uint32_t requestId;
    uint64_t sinceMs;
};
std::vector<Owed> g_owed;

N::Session* g_session = nullptr;
uint32_t g_uses = 0, g_fills = 0, g_consumed = 0, g_filled = 0, g_orphans = 0, g_malformed = 0, g_expired = 0, g_noWorld = 0;
uint32_t g_overBudget = 0, g_holeGoneAtFill = 0, g_scopeFailed = 0, g_verbFailed = 0, g_answersHeld = 0, g_held = 0;
uint32_t g_consumedWithheld = 0, g_unmeasured = 0, g_owedGaveUp = 0, g_heldDropped = 0, g_boxUnread = 0, g_carriedUses = 0;
uint32_t g_refused[N::bury_reason::kCount] = {};
bool g_overBudgetSaid = false, g_heldSaid = false, g_malformedSaid = false, g_owedGaveUpSaid = false, g_orphanSaid = false;
bool g_carriedHandSaid = false;

// The lane's reason for a record its rule refused (erie, plant): set by Allow inside JudgeTail, read by the caller, since a verdict of
// hand_carry is only Ok, Malformed or Unavailable.
uint8_t g_allowReason = 0;

// The dev row of the hostile drill's bury_use arm: the host runs every use that names a living hole, resolved once.
bool JudgeOff() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::bury_judge_off);
    return s;
}

// The dev row of the bury drill's fill arm: the host never answers Consumed, resolved once.
bool ConsumedOff() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::bury_consumed_off);
    return s;
}

const char* ReasonText(uint8_t r) {
    switch (r) {
    case N::bury_reason::kFar:    return "the place is past the sender's reach";
    case N::bury_reason::kDead:   return "the hole or the ball is gone, or the hole cannot take a use";
    case N::bury_reason::kHand:   return "the sender's hand does not show the item the use carries (class or name)";
    case N::bury_reason::kFilter: return "the hole's own verb refused the item";
    case N::bury_reason::kErie:   return "an erie plush has no lane here";
    case N::bury_reason::kPlant:  return "a plant has no lane in a hole";
    case N::bury_reason::kBusy:   return "an earlier use of the sender is still waiting to be run";
    case N::bury_reason::kCannot: return "the host's requester-feedback seams are refused for this process";
    default:                      return "?";
    }
}

// A refusal: counted, said once per sender per kSayMs, and answered (within the sender's answer budget).
void Refuse(uint8_t slot, uint32_t requestId, uint8_t reason) {
    ++g_refused[reason];
    Slot& sl = g_slots[slot];
    const uint64_t now = N::NowMs();
    if (now >= sl.nextSayMs) {
        sl.nextSayMs = now + kSayMs;
        UE_LOGW("bury: slot %u's ask %u refused -- %s (#%u of this reason this session)", static_cast<unsigned>(slot), requestId,
                ReasonText(reason), g_refused[reason]);
    }
    if (!sl.answers.Take(kAnswerBudget, now)) {
        ++g_answersHeld;
        return;
    }
    N::BuryRefusedPayload p{};
    p.op = N::bury_answer_op::kRefused;
    p.requestId = requestId;
    p.reason = reason;
    g_session->SendReliableToSlot(slot, N::ReliableKind::BuryAnswer, &p, sizeof(p));
}

// A use refused as "hand": the refusal of Refuse, and, said once per sender, what the host saw. The record's class and name (the item the
// sender says it holds), what the hand lane shows for the slot (the class and name the sender last announced), and the test that failed:
// the class the record names, the name, or HeldWithin's window (the hand lane showed no such class within kHandLagMs of the ask).
void RefuseHand(uint8_t slot, uint32_t requestId, const SR::SaveRecord& record, const char* test) {
    Slot& sl = g_slots[slot];
    if (!sl.handSaid) {
        sl.handSaid = true;
        std::wstring name;
        SR::RecordName(record, name);
        UE_LOGW("bury: slot %u's use %u refused as hand: the record names class '%ls' name '%ls'; the hand lane shows class '%ls' name '%ls'; "
                "the test that failed: %s (HeldWithin's window %llu ms) -- said once per sender", static_cast<unsigned>(slot), requestId,
                record.className.c_str(), name.c_str(), coop::hand_item::HeldClass(slot).c_str(), coop::hand_item::HeldName(slot).c_str(), test,
                static_cast<unsigned long long>(HC::kHandLagMs));
    }
    Refuse(slot, requestId, N::bury_reason::kHand);
}

bool SendConsumed(uint8_t slot, uint32_t requestId) {
    N::BuryConsumedPayload p{};
    p.op = N::bury_answer_op::kConsumed;
    p.requestId = requestId;
    return g_session->SendReliableToSlot(slot, N::ReliableKind::BuryAnswer, &p, sizeof(p));
}

// The hole's verb took the use's item: counted, and the sender told (the word is owed, sent again each tick, if the link refuses it).
void AnswerConsumed(uint8_t slot, uint32_t requestId) {
    ++g_consumed;
    if (ConsumedOff()) {   // the red arm: the item is taken here and the client is never told
        ++g_consumedWithheld;
        UE_LOGI("bury: bury_consumed_off holds the Consumed answer of slot %u's use %u", static_cast<unsigned>(slot), requestId);
        return;
    }
    UE_LOGI("bury: slot %u's use %u: the hole's verb took the carried item", static_cast<unsigned>(slot), requestId);
    if (!SendConsumed(slot, requestId)) g_owed.push_back(Owed{slot, requestId, N::NowMs()});
}

// The lane's rule for a record's class, run by the hand carry once the class has resolved: an erie plush, and a list_farmPlants row, have
// no lane in a hole (processBuriedItem plants the one and raises erieRise for the other, neither of which crosses). The reason is the lane's.
HC::TailVerdict Allow(void* cls, const SR::SaveRecord& tail, const char** why) {
    void* const erie = OI::ClassByName(L"prop_eriePlush_C");
    if (erie && PR::WalksToBase(cls, erie)) {
        g_allowReason = N::bury_reason::kErie;
        if (why) *why = "an erie plush";
        return HC::TailVerdict::Malformed;
    }
    std::wstring name;
    if (!SR::RecordName(tail, name)) return HC::TailVerdict::Ok;   // the hand carry's own name check has refused a record with none
    if (!GP::FarmRowsReadable()) {
        if (why) *why = "list_farmPlants cannot be read yet";
        return HC::TailVerdict::Unavailable;
    }
    if (GP::IsFarmRow(name)) {
        g_allowReason = N::bury_reason::kPlant;
        if (why) *why = "a list_farmPlants row";
        return HC::TailVerdict::Malformed;
    }
    return HC::TailVerdict::Ok;
}

// The sender's puppet on the host once it has taken a pose, else null.
void* SenderPuppet(uint8_t slot) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
    return (rp && rp->valid() && rp->HasPose()) ? rp->GetActor() : nullptr;
}

float Distance(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// Whether `slot`'s hand holds an item of this name, as its owner last announced (the Aprop name, compared as an FName is).
bool NameHeld(uint8_t slot, const std::wstring& name) {
    const std::wstring held = coop::hand_item::HeldName(slot);
    return !held.empty() && ::_wcsicmp(held.c_str(), name.c_str()) == 0;
}

// The use of `slot` that waits for its tail or for the seams, if any: one per sender.
const Waiting* OpenUseOf(uint8_t slot) {
    for (const Waiting& w : g_waiting)
        if (w.slot == slot) return &w;
    for (const Joined& j : g_joined)
        if (j.w.slot == slot) return &j.w;
    return nullptr;
}

// A use whose ask and tail are both here: judged and run.
void RunUse(const Waiting& w, const SR::SaveRecord& record) {
    N::Session* const s = g_session;
    const uint8_t slot = w.slot;
    ++g_uses;
    void* const hole = HH::ActorOfId(w.holeId);
    if (!hole) return Refuse(slot, w.requestId, N::bury_reason::kDead);
    void* const puppet = SenderPuppet(slot);
    if (!JudgeOff()) {   // the red arm runs every use that names a living hole
        ue_wrap::FVector at{};
        if (!E::TryGetActorLocation(hole, at)) return Refuse(slot, w.requestId, N::bury_reason::kDead);
        const float reach = coop::bury_dig_host::SenderDistance(slot, at);
        if (reach < 0.f || reach > kReachUU) {   // out of reach, or no body to measure from
            if (reach < 0.f) ++g_unmeasured;
            return Refuse(slot, w.requestId, N::bury_reason::kFar);
        }
        // The hold the sender announced ahead of the ask is applied first, so the record is judged against the hand it was sent from.
        coop::hand_item::ApplyOwedNow(*s, slot);
        g_allowReason = 0;
        const char* why = "";
        const HC::TailVerdict verdict = HC::JudgeTail(record, slot, w.arrivedMs, &Allow, &why);
        if (verdict == HC::TailVerdict::Malformed) {
            if (g_allowReason != 0) return Refuse(slot, w.requestId, g_allowReason);
            ++g_malformed;   // a hostile record: dropped and counted, unanswered
            if (!g_malformedSaid) {
                g_malformedSaid = true;
                UE_LOGW("bury: slot %u's use %u carried a record the host drops (%s) -- counted, said once", static_cast<unsigned>(slot),
                        w.requestId, why);
            }
            return;
        }
        if (verdict == HC::TailVerdict::Unavailable) return RefuseHand(slot, w.requestId, record, why);   // the class is not loaded here, or the hand lane does not show it
        // The hand is judged by name too; the record's other fields are client-claimed beyond class and name (kerfur_disc_carry.h:1-60): the host builds the copy from what the client sent.
        std::wstring name;
        if (!SR::RecordName(record, name) || !NameHeld(slot, name)) return RefuseHand(slot, w.requestId, record, "the record's name is not the name the hand lane shows");
    }
    if (!puppet) return Refuse(slot, w.requestId, N::bury_reason::kFar);

    bool consumed = false, ran = false;
    {
        HC::HandScope hand(slot, record);
        if (!hand.ok()) {
            ++g_scopeFailed;
            return RefuseHand(slot, w.requestId, record, "no copy of the item could stand in the hand (the puppet, the class or the name)");   // it is not carried
        }
        E::MainPlayerGrabState gs{};
        E::ReadMainPlayerGrabState(puppet, gs);
        {
            RF::Scope feedback(slot, w.requestId);   // the verb's hint and sounds are the requester's; RunJoined runs a use only once the seams stand
            ran = DU::PlayerUsedOn(hole, puppet, gs.holdingActor);
        }
        if (!ran) ++g_verbFailed;
        consumed = ran && hand.Consumed();
        hand.Close();   // the puppet's hand is its own again, and a copy the verb left is gone, before the answer
    }
    if (!consumed) return Refuse(slot, w.requestId, ran ? N::bury_reason::kFilter : N::bury_reason::kDead);
    AnswerConsumed(slot, w.requestId);
}

// A use with a held dirtball refused as "hand": the refusal of Refuse and, said once per session, what the drive table shows: the actor
// the sender's drive moves (or none), the slot that drives the ball (or none), so a wrong premise about "the sender holds it" reads at once.
void RefuseCarriedHand(uint8_t slot, uint32_t requestId, uint32_t eid, void* ball, const char* test) {
    if (!g_carriedHandSaid) {
        g_carriedHandSaid = true;
        void* const driven = coop::remote_prop::DrivenActorOf(slot);
        UE_LOGW("bury: slot %u's use %u of a held dirtball (prop %u, actor %p, class '%ls') refused as hand: %s; the drive table shows slot %u "
                "driving %p (class '%ls') and the ball driven by slot %d -- said once", static_cast<unsigned>(slot), requestId, eid, ball,
                ball ? R::ClassNameOf(ball).c_str() : L"none", test, static_cast<unsigned>(slot), driven,
                driven ? R::ClassNameOf(driven).c_str() : L"none", coop::remote_prop::DrivingSlotOf(ball));
    }
    Refuse(slot, requestId, N::bury_reason::kHand);
}

// The puppet's holding_actor is the ball while the hole's verb runs, as the verb reads the held actor off the player (dirthole.cpp:696),
// and a clump a client grabbed sits in the puppet's grabbing_actor instead. What the puppet held before is written back on every path.
class HoldingScope {
public:
    HoldingScope(void* puppet, void* ball) {
        E::MainPlayerGrabState gs{};
        if (!E::ReadMainPlayerGrabState(puppet, gs) || !E::WriteMainPlayerHoldingActor(puppet, ball)) return;
        puppet_ = puppet;
        previous_ = gs.holdingActor;
    }
    ~HoldingScope() {
        if (puppet_) E::WriteMainPlayerHoldingActor(puppet_, previous_);
    }
    HoldingScope(const HoldingScope&) = delete;
    HoldingScope& operator=(const HoldingScope&) = delete;
    bool ok() const { return puppet_ != nullptr; }

private:
    void* puppet_ = nullptr;
    void* previous_ = nullptr;
};

// A use with a held dirtball: the hole's own verb run with the host's own ball in the sender's puppet's hand. The ball is the host's prop the
// sender holds (its drive), so nothing is copied and its destroy by the verb reaches every peer as the prop lane's.
void RunUseCarried(const Waiting& w, uint32_t eid) {
    const uint8_t slot = w.slot;
    ++g_uses;
    ++g_carriedUses;
    void* const hole = HH::ActorOfId(w.holeId);
    if (!hole) return Refuse(slot, w.requestId, N::bury_reason::kDead);
    void* const ball = coop::element::LivePropActor(eid);
    if (!ball) return Refuse(slot, w.requestId, N::bury_reason::kDead);
    if (!DU::IsDirtball(ball)) return RefuseCarriedHand(slot, w.requestId, eid, ball, "the prop the ask names is no prop_dirtball_C");
    void* const puppet = SenderPuppet(slot);
    if (!JudgeOff()) {   // the red arm runs every use that names a living hole
        ue_wrap::FVector at{};
        if (!E::TryGetActorLocation(hole, at)) return Refuse(slot, w.requestId, N::bury_reason::kDead);
        const float reach = coop::bury_dig_host::SenderDistance(slot, at);
        if (reach < 0.f || reach > kReachUU) {   // out of reach, or no body to measure from
            if (reach < 0.f) ++g_unmeasured;
            return Refuse(slot, w.requestId, N::bury_reason::kFar);
        }
        if (!coop::remote_prop::IsDrivenBy(ball, slot)) return RefuseCarriedHand(slot, w.requestId, eid, ball, "no drive of the sender moves the ball");
    }
    if (!puppet) return Refuse(slot, w.requestId, N::bury_reason::kFar);

    ue_wrap::CachedObjRef ballRef;
    ballRef.Set(ball);
    bool ran = false;
    {
        HoldingScope hand(puppet, ball);
        if (!hand.ok()) {
            ++g_scopeFailed;
            return RefuseCarriedHand(slot, w.requestId, eid, ball, "the ball could not stand in the puppet's hand");
        }
        RF::Scope feedback(slot, w.requestId);   // the verb's hint and sounds are the requester's; RunJoined runs a use only once the seams stand
        ran = DU::PlayerUsedOn(hole, puppet, ball);
    }
    if (!ran) ++g_verbFailed;
    if (!(ran && !ballRef.Alive())) return Refuse(slot, w.requestId, ran ? N::bury_reason::kFilter : N::bury_reason::kDead);
    AnswerConsumed(slot, w.requestId);
}

// A fill: the hole's own box overlap with the host's copy of the ball.
void RunFill(uint8_t slot, const N::BuryFillAskPayload& p) {
    ++g_fills;
    void* const hole = HH::ActorOfId(p.holeId);
    if (!hole) {   // the host's own physics filled it first: the effect is already crossing
        ++g_holeGoneAtFill;
        return;
    }
    void* const ball = coop::element::LivePropActor(p.ballEid);
    if (!ball) return Refuse(slot, p.requestId, N::bury_reason::kDead);
    if (!DU::FillsHole(ball)) return Refuse(slot, p.requestId, N::bury_reason::kDead);   // no ball that fills a hole: the prop the ask names is not one
    ue_wrap::FVector holeAt{}, ballAt{};
    if (!E::TryGetActorLocation(hole, holeAt) || !E::TryGetActorLocation(ball, ballAt) || Distance(holeAt, ballAt) > kReachUU)
        return Refuse(slot, p.requestId, N::bury_reason::kFar);
    const float reach = coop::bury_dig_host::SenderDistance(slot, ballAt);
    if (reach < 0.f || reach > kReachUU) {
        if (reach < 0.f) ++g_unmeasured;
        return Refuse(slot, p.requestId, N::bury_reason::kFar);
    }
    // The overlap is the host's own to find, not the client's word: the host's copy of the ball must stand at the hole's box. The 300 cm
    // above bounds the claim; the box is the test.
    const DU::AtBox atBox = DU::ActorAtBox(hole, ball, kBoxTolUU);
    if (atBox != DU::AtBox::Inside) {
        if (atBox == DU::AtBox::Unknown) ++g_boxUnread;
        return Refuse(slot, p.requestId, N::bury_reason::kFar);
    }
    if (!DU::BoxOverlap(hole, ball)) {
        ++g_verbFailed;
        return;
    }
    ++g_filled;
    UE_LOGI("bury: slot %u's fill %u: the hole's overlap ran with the host's copy of prop %u", static_cast<unsigned>(slot), p.requestId, p.ballEid);
}

// The joined uses run once the requester-feedback seams stand: the verb's hint and sounds are the requester's and never the host's, so
// before that edge a use is held, not run.
void RunJoined() {
    if (g_joined.empty()) return;
    // Seams refused for this process never stand: a held use is answered "cannot", as the disc lane answers Unavailable, so the sender
    // keeps its item and its pending entry ends.
    if (RF::Refused()) {
        for (const Joined& j : g_joined) Refuse(j.w.slot, j.w.requestId, N::bury_reason::kCannot);
        g_joined.clear();
        return;
    }
    if (!RF::Ready()) return;
    // A run is a span copy, the game's whole verb and a destroy: at most kRunsPerTick of them land in one tick, whatever the senders sent
    // (one use of each waits at a time), and the rest run on the ticks after.
    for (size_t ran = 0; ran < kRunsPerTick && !g_joined.empty(); ++ran) {
        const Joined j = std::move(g_joined.front());
        g_joined.erase(g_joined.begin());
        if (j.carriedEid != 0) RunUseCarried(j.w, j.carriedEid);
        else RunUse(j.w, j.record);
    }
}

}  // namespace

void Install(coop::net::Session* session) { g_session = session; }

void OnAsk(uint8_t slot, const coop::bury_wire::Ask& ask) {
    N::Session* const s = g_session;
    if (!s || !s->running() || s->role() != N::Role::Host || slot == 0 || slot >= coop::players::kMaxPeers) return;
    if (ask.op != N::bury_ask_op::kUse && ask.op != N::bury_ask_op::kFill && ask.op != N::bury_ask_op::kUseCarried) return;
    if (!s->IsSlotWorldReady(slot)) {   // a sender with no world uses nothing: no answer, as it has no way to say one
        ++g_noWorld;
        return;
    }
    Slot& sl = g_slots[slot];
    const uint64_t now = N::NowMs();
    if (!sl.asks.Take(kAskBudget, now)) {
        ++g_overBudget;
        if (!g_overBudgetSaid) {
            g_overBudgetSaid = true;
            UE_LOGW("bury: slot %u asks to use or fill faster than %.0f a second -- the asks past its budget are dropped unanswered (counted, said once)",
                    static_cast<unsigned>(slot), static_cast<double>(kAskBudget.perSecond));
        }
        return;
    }
    if (ask.op == N::bury_ask_op::kFill) {
        // A fill reads no hand and applies no owed hold: it is judged on the ball's prop and the puppet's pose alone.
        RunFill(slot, ask.fill);
        return;
    }
    const bool carried = ask.op == N::bury_ask_op::kUseCarried;
    const uint32_t requestId = carried ? ask.useCarried.requestId : ask.use.requestId;
    if (const Waiting* const open = OpenUseOf(slot)) {   // one use of a sender waits at a time, never two run
        if (open->requestId == requestId) return;   // an id asked twice: the first stands
        return Refuse(slot, requestId, N::bury_reason::kBusy);
    }
    if (carried) {   // no tail to wait for: it runs once the requester-feedback seams stand
        g_joined.push_back(Joined{Waiting{slot, requestId, ask.useCarried.holeId, now, 0}, SR::SaveRecord{}, ask.useCarried.eid});
        return;
    }
    g_waiting.push_back(Waiting{slot, ask.use.requestId, ask.use.holeId, now, static_cast<uint16_t>(coop::bury_wire::CarryMaxChunks())});
}

void OnCarryChunk(uint8_t slot, const coop::net::BlobChunkPayload& chunk) {
    N::Session* const s = g_session;
    if (!s || !s->running() || s->role() != N::Role::Host) return;
    if (!s->IsSlotWorldReady(slot)) {   // the ask path's rule: a sender with no world uses nothing
        ++g_noWorld;
        return;
    }
    // A chunk is assembled only for a use that asked. The ask took one token of the sender's ask budget and may bring at most the chunks a
    // record needs (CarryMaxChunks, about 150), so at the budget's 4 a second a sender can have about 600 chunks assembled and parsed a second:
    // bounded, though not charged per chunk. A chunk with no ask, or past its ask's allowance, is dropped before the assembler reserves or
    // parses anything.
    const auto it = std::find_if(g_waiting.begin(), g_waiting.end(),
                                 [&](const Waiting& w) { return w.slot == slot && w.requestId == chunk.blobSeq; });
    if (it == g_waiting.end() || it->chunksLeft == 0) {
        ++g_orphans;
        if (!g_orphanSaid) {
            g_orphanSaid = true;
            UE_LOGW("bury: slot %u sent a record chunk that names no waiting ask of its own, or more than its ask allows -- dropped before assembly "
                    "(counted, said once)", static_cast<unsigned>(slot));
        }
        return;
    }
    --it->chunksLeft;
    uint32_t requestId = 0;
    SR::SaveRecord record;
    const char* why = "";
    const coop::bury_use_wire::Feed feed = coop::bury_use_wire::OnChunk(chunk, slot, requestId, record, &why);
    if (feed == coop::bury_use_wire::Feed::Incomplete) return;
    const Waiting w = *it;
    g_waiting.erase(it);
    if (feed == coop::bury_use_wire::Feed::Malformed) {
        ++g_malformed;
        if (!g_malformedSaid) {
            g_malformedSaid = true;
            UE_LOGW("bury: slot %u's use %u carried a tail that does not parse (%s) -- dropped (counted, said once)", static_cast<unsigned>(slot),
                    requestId, why);
        }
        return;
    }
    g_joined.push_back(Joined{w, std::move(record)});
    if (!RF::Ready()) {   // the seams are polled, not announced: RunJoined runs the use at the tick they stand, or answers cannot if refused
        ++g_held;
        if (!g_heldSaid) {
            g_heldSaid = true;
            UE_LOGI("bury: slot %u's use %u waits: the requester-feedback seams are %s (counted, said once)", static_cast<unsigned>(slot), requestId,
                    RF::Refused() ? "refused for this process, so it is answered cannot" : "not up yet");
        }
    }
}

void Tick() {
    coop::bury_use_wire::Sweep();
    RunJoined();
    if (!g_waiting.empty()) {
        const uint64_t now = N::NowMs();
        const size_t before = g_waiting.size();
        g_waiting.erase(std::remove_if(g_waiting.begin(), g_waiting.end(), [now](const Waiting& w) { return now - w.arrivedMs > coop::bury_use_wire::kTailTtlMs; }),
                        g_waiting.end());
        g_expired += static_cast<uint32_t>(before - g_waiting.size());
    }
    if (g_owed.empty() || !g_session) return;
    const uint64_t now = N::NowMs();
    g_owed.erase(std::remove_if(g_owed.begin(), g_owed.end(),
                                [now](const Owed& o) {
                                    if (now - o.sinceMs <= coop::bury_use_wire::kConsumedOwedMs) return SendConsumed(o.slot, o.requestId);
                                    ++g_owedGaveUp;
                                    if (!g_owedGaveUpSaid) {
                                        g_owedGaveUpSaid = true;
                                        UE_LOGW("bury: the link took no Consumed of slot %u's use %u in %llu s -- given up: the host took the item "
                                                "and that client still holds its own (counted, said once)", static_cast<unsigned>(o.slot), o.requestId,
                                                static_cast<unsigned long long>(coop::bury_use_wire::kConsumedOwedMs / 1000));
                                    }
                                    return true;
                                }),
                 g_owed.end());
}

void OnPeerGone(uint8_t slot) {
    coop::bury_use_wire::OnPeerGone(slot);
    g_waiting.erase(std::remove_if(g_waiting.begin(), g_waiting.end(), [slot](const Waiting& w) { return w.slot == slot; }), g_waiting.end());
    for (const Joined& j : g_joined)
        if (j.w.slot == slot) {
            ++g_heldDropped;
            UE_LOGW("bury: slot %u left before its use %u, held for the requester-feedback seams, ran -- dropped and counted", static_cast<unsigned>(slot),
                    j.w.requestId);
        }
    g_joined.erase(std::remove_if(g_joined.begin(), g_joined.end(), [slot](const Joined& j) { return j.w.slot == slot; }), g_joined.end());
    for (const Owed& o : g_owed)
        if (o.slot == slot) UE_LOGW("bury: slot %u left before the Consumed of its use %u was told -- its item is kept there", static_cast<unsigned>(slot),
                                    o.requestId);
    g_owed.erase(std::remove_if(g_owed.begin(), g_owed.end(), [slot](const Owed& o) { return o.slot == slot; }), g_owed.end());
}

void OnDisconnect() {
    g_heldDropped += static_cast<uint32_t>(g_joined.size());
    uint32_t refused = 0;
    for (const uint32_t n : g_refused) refused += n;
    if (g_uses != 0 || g_fills != 0 || g_orphans != 0 || g_malformed != 0)
        UE_LOGI("bury: this session the host ran %u use(s) (%u consumed, %u answers withheld by the red) and %u fill(s) (%u ran, %u with the hole already "
                "gone), refused %u (far %u, dead %u, hand %u, filter %u, erie %u, plant %u, busy %u, cannot %u), %u held back from an answer, %u tail(s) that named no ask, "
                "%u malformed, %u ask(s) whose tail never completed, %u from a sender with no world, %u dropped past the ask budget, "
                "%u whose sender had no body, %u scopes that could not be built, %u verbs that did not run, %u held for the feedback "
                "seams (%u dropped with their sender), %u Consumed given up, %u fill(s) whose hole box did not read, %u use(s) of the above with a held "
                "dirtball", g_uses, g_consumed, g_consumedWithheld, g_fills, g_filled, g_holeGoneAtFill, refused,
                g_refused[N::bury_reason::kFar], g_refused[N::bury_reason::kDead], g_refused[N::bury_reason::kHand],
                g_refused[N::bury_reason::kFilter], g_refused[N::bury_reason::kErie], g_refused[N::bury_reason::kPlant],
                g_refused[N::bury_reason::kBusy], g_refused[N::bury_reason::kCannot], g_answersHeld, g_orphans, g_malformed, g_expired, g_noWorld, g_overBudget, g_unmeasured,
                g_scopeFailed, g_verbFailed, g_held, g_heldDropped, g_owedGaveUp, g_boxUnread, g_carriedUses);
    g_uses = g_fills = g_consumed = g_filled = g_orphans = g_malformed = g_expired = g_noWorld = 0;
    g_overBudget = g_holeGoneAtFill = g_scopeFailed = g_verbFailed = g_answersHeld = g_held = g_heldDropped = 0;
    g_consumedWithheld = g_unmeasured = g_owedGaveUp = g_boxUnread = g_carriedUses = 0;
    for (uint32_t& n : g_refused) n = 0;
    g_overBudgetSaid = g_heldSaid = g_malformedSaid = g_owedGaveUpSaid = g_orphanSaid = g_carriedHandSaid = false;
    g_waiting.clear();
    g_joined.clear();
    g_owed.clear();
    coop::bury_use_wire::OnDisconnect();
    g_session = nullptr;
}

}  // namespace coop::bury_use_host
