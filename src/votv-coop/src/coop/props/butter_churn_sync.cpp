// coop/props/butter_churn_sync.cpp -- see coop/props/butter_churn_sync.h.
//
// 0.9.0n. prop_butterchurn_C::playerUsedOn: with the player's `holding_name` `milk_n` and `milkPercent` at 0, the held
// carton is destroyed (`holding_actor`'s K2_DestroyActor) and `milkPercent` set to 100 (above 0, a hint and nothing).
// actionOptionIndex: action 4 adds 4 to `speed`, turns its tick on and starts its `sound`; action 7, with `hasButter`,
// makes the butter (`lib.prop to object` of the row `butter`: a food or a plain prop), puts it in the player's inventory
// (mainPlayer_C::putObjectInventory2, whose out `return` says whether it fit) and clears `hasButter` and `milkPercent`
// whatever that returned. Its ReceiveTick eases `speed_lerp` to `speed`, decays `speed`, turns the crank, and with milk in
// and no butter yet takes `dt * speed_lerp * 0.4` off `milkPercent`, the butter made when it runs out; at a `speed` of 0 it
// turns its tick and sound off. Nothing but the player's own `holding_*` and inventory is read of the player.
//
// The judge is the project's own, as coop/props/prop_switch_sync and coop/props/chip_scrap_sync: a per-sender IntentQueue,
// IntentTarget for the reach, a hold on the sender's body, and the use_deny cue for a refusal it could not foresee.

#include "coop/props/butter_churn_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/intent_authority.h"
#include "coop/element/registry.h"
#include "coop/net/intent_queue.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/hand_spend.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"  // PerSlotState
#include "coop/requester_feedback/requester_feedback.h"
#include "ue_wrap/actors/miner.h"       // ReadHold: the player's holding_name and holding_actor
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_instances.h"

#include <cstddef>
#include <cstdint>
#include <cwchar>
#include <iterator>
#include <map>
#include <string>
#include <utility>

namespace coop::butter_churn_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace sg = ue_wrap::script_gate;
namespace EL = coop::element;
namespace RF = coop::requester_feedback;
namespace M  = ue_wrap::miner;

UE_FACT_FN(kRowAction, "butter_churn_sync", L"prop_butterchurn_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowUsedOn, "butter_churn_sync", L"prop_butterchurn_C", L"playerUsedOn", Declared);
UE_FACT_FN(kRowTick, "butter_churn_sync", L"prop_butterchurn_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowPocket, "butter_churn_sync", L"mainPlayer_C", L"putObjectInventory2", Declared);
constexpr int kTagAction = 0x42434801, kTagUsedOn = 0x42434802, kTagTick = 0x42434803, kTagPocket = 0x42434804;  // 'BCH'

constexpr const wchar_t* kChurnClass = L"prop_butterchurn_C";
constexpr const wchar_t* kCartonHold = L"milk_n";
constexpr const wchar_t* kCartonClass = L"prop_snack_milk_C";
constexpr uint8_t kActChurn = 4, kActTake = 7;
constexpr uint8_t kOpChurn = 1, kOpPour = 2, kOpTake = 3, kOpTaken = 4, kOpReturned = 5, kOpPoured = 6, kOpNotPoured = 7;
constexpr uint8_t kGrantTake = 1, kGrantPour = 2;
constexpr float kPourMilk = 100.f;  // the milk a carton pours

// The lane's reach: the use trace's length, mainPlayer's armLength, 200 by default. The authority adds the churn's bounds
// and its allowance for a puppet's pose lagging its sender.
constexpr float kReachUU = 200.f;
// A hand cranks fast (action 4 adds 4 to `speed` a press and the tick decays it), so an honest sender's asks are a burst a
// second: the queue serves a fast hand late and refuses only past the cap, and the bucket bounds a forger, never a masher.
constexpr N::IntentBudget kBudget{8.0f, 8.0f};
constexpr size_t   kMaxPending = 16;
constexpr uint64_t kRefusalSayMs = 10000;
constexpr uint64_t kBodyWaitMs = 10000;  // a head that waits longer for a body that has taken a pose is refused: it holds its queue
constexpr size_t   kMaxHeld = 4096;  // the switch lane's bound: a joiner is sent one state per churn
constexpr int      kCap = 256;

N::Session* g_session = nullptr;
bool g_watched = false;
bool g_settled = false;
void* g_applying = nullptr;  // CLIENT: the churn whose own body runs for the host's state or grant: the gate lets it through
Counts g_counts;
bool g_liePoured = false;  // CLIENT, the drill's seam: a granted pour is answered "poured" whatever the copy's body did
void* g_churns[kCap];
bool g_snapshotFullSaid = false;
bool g_unaskedSaid = false;

// The developer knobs and the drill's reds (off).
bool TickSendOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::churn_tick_send_off);
    return s;
}
bool GateOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::churn_gate_off);
    return s;
}
bool GrantTwiceOn() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::churn_grant_twice);
    return s;
}
bool HolderOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::churn_holder_off);
    return s;
}
bool PourNoHandOn() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::churn_pour_nohand);
    return s;
}
bool ReachOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::churn_reach_off);
    return s;
}
bool PocketRefuseOn() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::churn_pocket_refuse);
    return s;
}

bool IsHost() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }
bool IsClient() { return g_session && g_session->running() && g_session->role() == N::Role::Client; }

bool IsChurn(void* obj) { return obj && R::IsLive(obj) && R::NameEquals(R::NameOf(R::ClassOf(obj)), kChurnClass); }

float* FloatAt(void* obj, R::InstanceOffset& field) {
    const int32_t off = obj ? field.Of(obj) : -1;
    return off >= 0 ? reinterpret_cast<float*>(static_cast<char*>(obj) + off) : nullptr;
}
R::InstanceOffset s_speed(L"speed"), s_milk(L"milkPercent");

// The tick reads and writes it every frame it runs: the property's place is kept per class, never walked for.
R::BoolOffset s_hasButter(L"hasButter");
bool ReadButter(void* obj, bool& out) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!s_hasButter.Of(obj, off, mask)) return false;
    out = (*(static_cast<uint8_t*>(obj) + off) & mask) != 0;
    return true;
}
void WriteButter(void* obj, bool on) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!s_hasButter.Of(obj, off, mask)) return;
    uint8_t& b = *(static_cast<uint8_t*>(obj) + off);
    b = on ? static_cast<uint8_t>(b | mask) : static_cast<uint8_t>(b & ~mask);
}

uint32_t EidOf(void* obj) {
    const EL::ElementId eid = EL::Registry::Get().EidForActor(obj);
    return eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

void* ChurnOfEid(uint32_t eid) {
    void* const churn = EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Prop);
    return IsChurn(churn) ? churn : nullptr;
}

// The churn's own action body, `action` pressed by `player` (null for the host's run of a client's crank: the body reads no
// player for it).
bool RunAction(void* churn, uint8_t action, void* player) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(churn), L"actionOptionIndex"));
    if (!f.valid()) return false;
    f.Set<void*>(L"player", player);
    f.Set<uint8_t>(L"action", action);
    return ue_wrap::Call(churn, f);
}

// The pour, `player`'s own hand: the body reads the player's `holding_name` and `holding_actor` alone.
bool RunUsedOn(void* churn, void* player) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(churn), L"playerUsedOn"));
    if (!f.valid()) return false;
    f.Set<void*>(L"player", player);
    return ue_wrap::Call(churn, f);
}

// `quiet`: the state is a refusal's answer or a join's snapshot, which repeat with no change to say; a grant and a real change
// of the churn are always said.
bool SendState(void* churn, int slot, uint8_t granted, bool quiet = false) {
    if (!g_session || !g_session->connected()) return false;
    N::ButterChurnStatePayload p{};
    p.eid = EidOf(churn);
    const float* const speed = FloatAt(churn, s_speed);
    const float* const milk = FloatAt(churn, s_milk);
    bool butter = false;
    if (!p.eid || !speed || !milk || !ReadButter(churn, butter)) return false;
    p.speed = *speed;
    p.milk = *milk;
    p.hasButter = butter ? 1 : 0;
    p.granted = granted;
    const bool ok = slot >= 0 ? g_session->SendReliableToSlot(static_cast<uint8_t>(slot), N::ReliableKind::ButterChurnState,
                                                              &p, sizeof(p))
                              : g_session->SendReliable(N::ReliableKind::ButterChurnState, &p, sizeof(p));
    if (!quiet || !ok)
        UE_LOGI("butter_churn: HOST churn eid %u: speed %.2f milk %.1f butter %u%hs -- sent to %hs (ok=%d)", p.eid, p.speed,
                p.milk, p.hasButter, granted == kGrantTake ? ", the take granted" : granted == kGrantPour ? ", the pour granted" : "",
                slot >= 0 ? "one slot" : "every client", ok ? 1 : 0);
    return ok;
}

// `retry`: the answer's resend, which says nothing more than the first send did.
bool SendAsk(uint32_t eid, uint8_t op, bool retry = false) {
    if (!eid || !g_session) return false;
    N::ButterChurnAskPayload p{};
    p.eid = eid;
    p.op = op;
    const bool ok = g_session->SendReliable(N::ReliableKind::ButterChurnAsk, &p, sizeof(p));
    if (ok && op < 8) ++g_counts.askedByOp[op];
    if (!retry || ok)
        UE_LOGI("butter_churn: CLIENT asked the host op %u (1 churn, 2 pour, 3 take, 4 taken, 5 returned, 6 poured, 7 not poured) "
                "of churn eid %u (ok=%d)", op, eid, ok ? 1 : 0);
    return ok;
}

// CLIENT: the answer to a grant ends the host's reservation and nothing else does (no expiry: the answer or the holder's
// leaving), so one that could not be sent waits here, a slot per churn, and goes out at the next tick that can send it.
std::map<uint32_t, uint8_t> g_pendingAnswer;

void SendAnswer(uint32_t eid, uint8_t op) {
    if (!SendAsk(eid, op)) g_pendingAnswer[eid] = op;
}

// ---- the host's reservations ------------------------------------------------------------------------------------------

// A pour or a take is two-phase: the host reserves the churn for the asker and grants, and the asker's answer ends it. One
// reservation a churn; it ends with the holder's answer or its leaving, as the snack's and the omega's do. The answer is
// the client's word, as MTA's vehicle enter request and notify are (CGame.cpp:3079-3449); coop/player/hand_spend.h says
// where the carton's spend departs from it.
struct Res {
    uint8_t slot;
    uint8_t kind;  // kGrantTake or kGrantPour
};
std::map<uint32_t, Res> g_res;

bool Reserved(uint32_t eid) { return g_res.find(eid) != g_res.end(); }

// ---- the host's judge -------------------------------------------------------------------------------------------------

const char* WhyText(Why w) {
    switch (w) {
    case Why::NotWorldReady: return "the sender's world is not announced";
    case Why::QueueFull:     return "the sender's queue is full";
    case Why::BadOp:         return "an op the lane does not know";
    case Why::Dead:          return "the sender is dead";
    case Why::NoProp:        return "no live churn answers to the element id";
    case Why::OutOfReach:    return "the churn is out of the sender's reach";
    case Why::NoTarget:      return "the churn's place does not read, so its reach cannot be measured";
    case Why::NoCarton:      return "the sender's hand holds no carton of milk";
    case Why::PourFull:      return "the churn holds milk or butter already";
    case Why::NoButter:      return "the churn holds no butter";
    case Why::Reserved:      return "a pour or a take is already reserved on the churn";
    case Why::NotHolder:     return "the sender holds no reservation of that kind on the churn";
    case Why::kCount:        break;
    }
    return "?";
}

// One sender: its queued asks with their bucket, and the latches that clear with its occupant.
struct Slot {
    N::IntentQueue<N::ButterChurnAskPayload> queue;
    uint64_t nextSayMs = 0;    // a refusal is said once per kRefusalSayMs
    bool     waitSaid = false;  // a wait for the body, said once a streak
    uint64_t waitSinceMs = 0;   // when the head began to wait for the body; 0 when it does not
};
coop::roster_ledger::PerSlotState<Slot> g_slots;

// A refusal: counted, said once per slot per kRefusalSayMs. The asker is answered with the host's state where a churn
// resolves, except for a sender not in the world and a flood, which are answered nothing; it hears use_deny for an act it
// could not foresee (not for a malformed op, a dead sender, or any of those).
void Refuse(N::Session& s, uint8_t slot, uint32_t eid, Why why, void* churn) {
    ++g_counts.refused;
    ++g_counts.refusedBy[static_cast<int>(why)];
    Slot& sl = g_slots[slot];
    const uint64_t now = N::NowMs();
    if (now >= sl.nextSayMs) {
        sl.nextSayMs = now + kRefusalSayMs;
        UE_LOGW("butter_churn: HOST slot %u's ask of eid %u refused -- %s (#%u this session)", static_cast<unsigned>(slot), eid,
                WhyText(why), g_counts.refused);
    }
    const bool answered = churn && why != Why::NotWorldReady && why != Why::QueueFull && why != Why::NoProp;
    if (answered && SendState(churn, slot, 0, true)) ++g_counts.answered;
    const bool cue = why == Why::OutOfReach || why == Why::NoTarget || why == Why::NoCarton || why == Why::PourFull ||
                     why == Why::NoButter || why == Why::Reserved || why == Why::NotHolder;
    if (cue) {
        ++g_counts.cues;
        RF::Deny(s, slot);
    }
}

bool CartonInHand(N::Session& s, uint8_t slot) {
    coop::hand_item::ApplyOwedNow(s, slot);
    return _wcsicmp(coop::hand_item::HeldItem(slot).c_str(), kCartonHold) == 0;
}

// Op 2: the pour is reserved for the asker and granted; the milk goes in at its answer.
bool JudgePour(N::Session& s, uint8_t slot, uint32_t eid, void* churn) {
    if (!PourNoHandOn() && !CartonInHand(s, slot)) { Refuse(s, slot, eid, Why::NoCarton, churn); return true; }
    bool butter = false;
    const float* const milk = FloatAt(churn, s_milk);
    if (!milk || !ReadButter(churn, butter) || *milk > 0.f || butter) { Refuse(s, slot, eid, Why::PourFull, churn); return true; }
    if (!GrantTwiceOn() && Reserved(eid)) { Refuse(s, slot, eid, Why::Reserved, churn); return true; }
    g_res[eid] = Res{slot, kGrantPour};
    ++g_counts.grantedPour;
    UE_LOGI("butter_churn: HOST slot %u's pour into churn eid %u is reserved and granted", static_cast<unsigned>(slot), eid);
    SendState(churn, slot, kGrantPour);
    return true;
}

// Op 3: the butter is reserved for the asker and granted; it is cleared at its answer.
bool JudgeTake(N::Session& s, uint8_t slot, uint32_t eid, void* churn) {
    bool butter = false;
    if (!ReadButter(churn, butter) || !butter) { Refuse(s, slot, eid, Why::NoButter, churn); return true; }
    if (!GrantTwiceOn() && Reserved(eid)) { Refuse(s, slot, eid, Why::Reserved, churn); return true; }
    g_res[eid] = Res{slot, kGrantTake};
    ++g_counts.grantedTake;
    UE_LOGI("butter_churn: HOST slot %u's take of churn eid %u's butter is reserved and granted", static_cast<unsigned>(slot),
            eid);
    SendState(churn, slot, kGrantTake);
    return true;
}

// Ops 4..7: the holder's answer to its grant, taken at the receive edge and never queued: a queue behind a flood would hold the
// reservation (MTA takes VEHICLE_NOTIFY_IN inline, CGame.cpp:3373-3448). A peer that holds no reservation of the kind is
// refused.
bool JudgeAnswer(N::Session& s, uint8_t slot, uint32_t eid, uint8_t op, void* churn) {
    const uint8_t kind = op == kOpTaken || op == kOpReturned ? kGrantTake : kGrantPour;
    const auto it = g_res.find(eid);
    const bool holder = it != g_res.end() && it->second.slot == slot && it->second.kind == kind;
    if (!holder && !HolderOff()) { Refuse(s, slot, eid, Why::NotHolder, churn); return true; }
    if (holder) g_res.erase(it);
    if (op == kOpTaken) {
        WriteButter(churn, false);
        if (float* const milk = FloatAt(churn, s_milk)) *milk = 0.f;
        ++g_counts.taken;
        UE_LOGI("butter_churn: HOST slot %u took churn eid %u's butter", static_cast<unsigned>(slot), eid);
        SendState(churn, -1, 0);
    } else if (op == kOpReturned) {
        ++g_counts.returned;
        UE_LOGI("butter_churn: HOST slot %u returned churn eid %u's butter: its inventory took none", static_cast<unsigned>(slot),
                eid);
        SendState(churn, slot, 0);
    } else if (op == kOpPoured) {
        coop::hand_item::ApplyOwedNow(s, slot);
        if (!PourNoHandOn() && !coop::hand_spend::Spend(slot, kCartonClass, 1)) {
            Refuse(s, slot, eid, Why::NoCarton, churn);
            return true;
        }
        if (float* const milk = FloatAt(churn, s_milk)) *milk = kPourMilk;
        ++g_counts.poured;
        UE_LOGI("butter_churn: HOST slot %u poured milk into churn eid %u", static_cast<unsigned>(slot), eid);
        SendState(churn, -1, 0);
    } else {
        ++g_counts.notPoured;
        UE_LOGI("butter_churn: HOST slot %u's pour into churn eid %u did not run -- the reservation is released",
                static_cast<unsigned>(slot), eid);
        SendState(churn, slot, 0);
    }
    return true;
}

// False keeps the ask at its sender's queue head: the host has no body for the sender yet (no puppet, or its first pose has
// not arrived), so its reach cannot be measured. Everything else is run or refused, and consumed.
bool Execute(N::Session& s, uint8_t slot, const N::ButterChurnAskPayload& p) {
    if (!s.IsSlotWorldReady(slot)) {
        Refuse(s, slot, p.eid, Why::NotWorldReady, nullptr);
        return true;
    }
    if (p.op < kOpChurn || p.op > kOpTake) {
        Refuse(s, slot, p.eid, Why::BadOp, ChurnOfEid(p.eid));
        return true;
    }
    if (coop::players::Registry::Get().LifeOf(slot) == coop::players::PuppetLife::Dead) {
        Refuse(s, slot, p.eid, Why::Dead, ChurnOfEid(p.eid));
        return true;
    }
    const EL::IntentSubject subject = EL::IntentTarget::ForClientIntent(s, slot, kReachUU)
                                          .Resolve(static_cast<EL::ElementId>(p.eid), EL::ElementType::Prop);
    if (subject.outcome == EL::IntentOutcome::NoBody) {
        Slot& sl = g_slots[slot];
        const uint64_t now = N::NowMs();
        if (!sl.waitSaid) {
            sl.waitSaid = true;
            sl.waitSinceMs = now;
            UE_LOGI("butter_churn: HOST slot %u's asks wait: the host has no body for it yet", static_cast<unsigned>(slot));
        }
        if (now - sl.waitSinceMs < kBodyWaitMs) return false;
        sl.waitSinceMs = 0;
        Refuse(s, slot, p.eid, Why::NoTarget, ChurnOfEid(p.eid));  // answered and cued, as a reach that cannot be measured
        return true;
    }
    void* const churn = IsChurn(subject.actor) ? subject.actor : nullptr;
    if (!churn || subject.outcome == EL::IntentOutcome::NoRow || subject.outcome == EL::IntentOutcome::StaleDead ||
        subject.outcome == EL::IntentOutcome::WrongType) {
        Refuse(s, slot, p.eid, Why::NoProp, nullptr);
        return true;
    }
    if (!subject && !(ReachOff() && subject.outcome == EL::IntentOutcome::OutOfReach)) {
        Refuse(s, slot, p.eid, subject.outcome == EL::IntentOutcome::NoTarget ? Why::NoTarget : Why::OutOfReach, churn);
        return true;
    }
    if (p.op == kOpPour) return JudgePour(s, slot, p.eid, churn);
    if (p.op == kOpTake) return JudgeTake(s, slot, p.eid, churn);
    ++g_counts.churned;
    const bool ran = RunAction(churn, kActChurn, nullptr);  // its end is watched: every client hears it
    UE_LOGI("butter_churn: HOST slot %u churned churn eid %u (ran=%d)", static_cast<unsigned>(slot), p.eid, ran ? 1 : 0);
    return true;
}

// ---- the watches ------------------------------------------------------------------------------------------------------

uint8_t ActionOf(const sg::Call& c) {
    static R::ParamOffset s_action(L"action");
    const int32_t off = c.function && c.locals ? s_action.Of(c.function) : -1;
    return off >= 0 ? c.locals[off] : 0xFF;
}

void LocalDeny() {
    void* const me = coop::players::Registry::Get().Local();
    void* const cue = RF::DenyCue();
    if (me && cue) E::PlaySound2D(me, cue, 1.f, 1.f, 0.f, true);
}

// CLIENT: this press is asked of the host. A press that cannot be asked (the churn has no element id yet) is the game's
// own, said once.
sg::Verdict AskOrRun(void* churn, uint8_t op) {
    if (GateOff()) {
        if (++g_counts.gateRan == 1)
            UE_LOGI("butter_churn: CLIENT churn_gate_off -- op %u runs on this copy (#1 this session)", op);
        return sg::Verdict::Run;
    }
    const uint32_t eid = EidOf(churn);
    if (SendAsk(eid, op)) return sg::Verdict::Cancel;
    if (!g_unaskedSaid) {
        g_unaskedSaid = true;
        if (!eid) UE_LOGW("butter_churn: CLIENT the churn has no element id yet -- the press runs on this copy alone (said once)");
        else UE_LOGW("butter_churn: CLIENT the ask for churn eid %u could not be sent -- the press runs on this copy alone (said once)", eid);
    }
    return sg::Verdict::Run;
}

// A churn or a take. CLIENT: the host's to judge; any other action, or the body run for the host's state, runs. HOST: the
// host player's own take is refused while a take or a pour is reserved for a client, whose answer would duplicate it (the
// host's pour in OnUsedOnPre the same).
sg::Verdict OnActionPre(const sg::Call& c) {
    if (!c.object) return sg::Verdict::Run;
    const uint8_t action = ActionOf(c);
    if (action != kActChurn && action != kActTake) return sg::Verdict::Run;
    if (IsHost()) {
        if (action != kActTake || !Reserved(EidOf(c.object))) return sg::Verdict::Run;
        LocalDeny();
        return sg::Verdict::Cancel;
    }
    if (!IsClient() || c.object == g_applying) return sg::Verdict::Run;
    return AskOrRun(c.object, action == kActChurn ? kOpChurn : kOpTake);
}

// HOST: a churn or a take ran on its copy (its player's, or a client's crank it ran): every client hears it.
void OnActionPost(const sg::Call& c) {
    if (!IsHost() || !c.object) return;
    const uint8_t action = ActionOf(c);
    if (action == kActChurn || action == kActTake) SendState(c.object, -1, 0);
}

// CLIENT: the player pours a carton: asked, so a copy with milk in is answered by the host and not by the game's hint.
sg::Verdict OnUsedOnPre(const sg::Call& c) {
    if (IsHost() && c.object && Reserved(EidOf(c.object))) {  // a reserved pour or take is the asker's: the host's own would duplicate it
        LocalDeny();
        return sg::Verdict::Cancel;
    }
    if (!IsClient() || !c.object || !c.locals || c.object == g_applying) return sg::Verdict::Run;
    static R::ParamOffset s_player(L"player");
    const int32_t off = s_player.Of(c.function);
    void* const player = off >= 0 ? *reinterpret_cast<void**>(c.locals + off) : nullptr;
    std::wstring name;
    void* held = nullptr;
    if (!player || !M::ReadHold(player, name, held) || _wcsicmp(name.c_str(), kCartonHold) != 0) return sg::Verdict::Run;
    return AskOrRun(c.object, kOpPour);
}

// HOST: the host player's own pour is the churn's change like any other.
void OnUsedOnPost(const sg::Call& c) {
    if (IsHost() && c.object) SendState(c.object, -1, 0);
}

// The churn's tick runs only while it turns. HOST: the butter edge of it is announced (nothing else announces it).
// CLIENT: the copy's own tick runs for its crank and sound, and keeps the host's milk and butter, written back after.
struct TickMemo {
    void* churn = nullptr;
    float milk = 0.f;
    bool  butter = false;
};
TickMemo g_tick;

sg::Verdict OnTickPre(const sg::Call& c) {
    g_tick.churn = nullptr;
    if (!c.object || !(IsHost() || IsClient())) return sg::Verdict::Run;
    const float* const milk = FloatAt(c.object, s_milk);
    bool butter = false;
    if (!milk || !ReadButter(c.object, butter)) return sg::Verdict::Run;
    g_tick = TickMemo{c.object, *milk, butter};
    return sg::Verdict::Run;
}

void OnTickPost(const sg::Call& c) {
    if (!c.object || c.object != g_tick.churn) return;
    const TickMemo before = g_tick;
    g_tick.churn = nullptr;
    if (IsClient()) {  // as MTA rewrites a locked health each frame (CClientPed.cpp:2796 m_bHealthLocked)
        if (float* const milk = FloatAt(c.object, s_milk)) *milk = before.milk;
        WriteButter(c.object, before.butter);
        return;
    }
    bool butter = false;
    if (!IsHost() || before.butter || !ReadButter(c.object, butter) || !butter || TickSendOff()) return;
    ++g_counts.tickSent;
    SendState(c.object, -1, 0);
}

// CLIENT: a granted take runs the copy's own action 7; the butter it makes goes through putObjectInventory2, whose input
// and answer are read here (and the knob can refuse it, as a full inventory would).
bool g_takeRunning = false;
ue_wrap::CachedObjRef g_takeActor;
int g_takeResult = -1;  // -1 the pocket never answered, 0 it did not fit, 1 it did

sg::Verdict OnPocketPre(const sg::Call& c) {
    if (!g_takeRunning || !IsClient() || !c.locals) return sg::Verdict::Run;
    static R::ParamOffset s_pin(L"InputPin");
    const int32_t off = s_pin.Of(c.function);
    void* const pin = off >= 0 ? *reinterpret_cast<void**>(c.locals + off) : nullptr;
    g_takeActor.Set(pin);
    return PocketRefuseOn() ? sg::Verdict::Cancel : sg::Verdict::Run;
}

void OnPocketPost(const sg::Call& c) {
    if (!g_takeRunning || !IsClient() || !c.locals) return;
    static R::ParamOffset s_ret(L"return");
    const int32_t off = s_ret.Of(c.function);
    if (off < 0) return;
    const uint8_t* const out = sg::OutParamPtr(c, off);
    g_takeResult = (out ? *out : c.locals[off]) != 0 ? 1 : 0;
}

// ---- the client's side of a grant ---------------------------------------------------------------------------------------

// A granted pour: the copy's own playerUsedOn runs under the bypass, the carton destroyed and the milk set on the copy, and
// the answer says whether the carton went in.
void RunGrantedPour(void* churn, uint32_t eid) {
    void* const player = coop::players::Registry::Get().Local();
    std::wstring name;
    void* carton = nullptr;
    ue_wrap::CachedObjRef ref;
    if (player && M::ReadHold(player, name, carton) && carton) ref.Set(carton);
    g_applying = churn;
    const bool ran = player && RunUsedOn(churn, player);
    g_applying = nullptr;
    const bool gone = g_liePoured || (ran && ref.Raw() && !ref.Alive());
    UE_LOGI("butter_churn: CLIENT the host granted the pour into churn eid %u -- the carton is %hs (ran=%d)", eid,
            gone ? "gone" : "still in the hand", ran ? 1 : 0);
    SendAnswer(eid, gone ? kOpPoured : kOpNotPoured);
}

// A granted take: the copy's own action 7 runs under the bypass and the latch, its butter pocketed into this player's own
// inventory; the answer says whether it fit. A butter that did not fit is destroyed: the host keeps the churn's.
void RunGrantedTake(void* churn, uint32_t eid) {
    void* const player = coop::players::Registry::Get().Local();
    g_applying = churn;
    g_takeRunning = true;
    g_takeActor.Set(nullptr);
    g_takeResult = -1;
    WriteButter(churn, true);
    const bool ran = player && RunAction(churn, kActTake, player);
    g_takeRunning = false;
    g_applying = nullptr;
    const bool pocketed = ran && g_takeResult == 1;
    if (pocketed) {
        ++g_counts.pocketed;
    } else {
        ++g_counts.pocketFailed;
        if (void* const butter = g_takeActor.Get()) E::DestroyActor(butter);
    }
    UE_LOGI("butter_churn: CLIENT the host granted churn eid %u's butter -- %hs (ran=%d)", eid,
            pocketed ? "pocketed" : "not pocketed, returned", ran ? 1 : 0);
    g_takeActor.Set(nullptr);
    SendAnswer(eid, pocketed ? kOpTaken : kOpReturned);
}

// CLIENT: the host's state on its copy. A crank the host ran replays through the copy's own action 4, so its crank turns
// and its sound plays; a grant runs the copy's own body first, and the state's fields are written after, as the host
// holds them. False when this copy is not bound or not live.
bool TakeState(const N::ButterChurnStatePayload& p) {
    void* const churn = ChurnOfEid(p.eid);
    float* const speed = FloatAt(churn, s_speed);
    float* const milk = FloatAt(churn, s_milk);
    if (!churn || !speed || !milk) return false;
    if (p.granted == kGrantPour) {
        RunGrantedPour(churn, p.eid);
    } else if (p.granted == kGrantTake) {
        RunGrantedTake(churn, p.eid);
    } else if (p.speed > *speed + 0.5f) {
        g_applying = churn;
        RunAction(churn, kActChurn, nullptr);
        g_applying = nullptr;
    }
    *speed = p.speed;
    *milk = p.milk;
    WriteButter(churn, p.hasButter != 0);
    return true;
}

// A state waits by churn, the newest: a copy not bound yet. The bound is the switch lane's, and a state past it is dropped,
// said and counted, never taken silently.
std::map<uint32_t, N::ButterChurnStatePayload> g_held;
uint64_t g_heldDropSayMs = 0;

void Hold(const N::ButterChurnStatePayload& p) {
    auto it = g_held.find(p.eid);
    if (it == g_held.end() && g_held.size() >= kMaxHeld) {
        ++g_counts.heldDropped;
        const uint64_t now = N::NowMs();
        if (now >= g_heldDropSayMs) {
            g_heldDropSayMs = now + kRefusalSayMs;
            UE_LOGW("butter_churn: CLIENT %zu states are held for copies not bound -- eid %u's is dropped (#%u this session)",
                    kMaxHeld, p.eid, g_counts.heldDropped);
        }
        return;
    }
    g_held[p.eid] = p;
}

}  // namespace

const char* WhyName(Why w) { return WhyText(w); }

Counts Read() {
    Counts c = g_counts;
    c.held = static_cast<uint32_t>(g_held.size());
    return c;
}

void Install(N::Session* session) {
    g_session = session;
    if (g_watched) return;
    g_watched = true;
    const bool a = sg::WatchName(kRowAction, kTagAction, &OnActionPre, &OnActionPost);
    const bool u = sg::WatchName(kRowUsedOn, kTagUsedOn, &OnUsedOnPre, &OnUsedOnPost);
    const bool t = sg::WatchName(kRowTick, kTagTick, &OnTickPre, &OnTickPost);
    const bool k = sg::WatchName(kRowPocket, kTagPocket, &OnPocketPre, &OnPocketPost);
    if (!a || !u || !t || !k)
        UE_LOGE("butter_churn: a watch was refused (action=%d usedOn=%d tick=%d pocket=%d)", a ? 1 : 0, u ? 1 : 0, t ? 1 : 0,
                k ? 1 : 0);
}

void Tick() {
    if (g_watched && !g_settled) {
        sg::ResolvePendingNames();
        if (sg::NameWatchSettled(kRowAction, kTagAction) && sg::NameWatchSettled(kRowUsedOn, kTagUsedOn) &&
            sg::NameWatchSettled(kRowTick, kTagTick) && sg::NameWatchSettled(kRowPocket, kTagPocket)) {
            g_settled = true;
            const bool a = sg::NameWatchLive(kRowAction, kTagAction), u = sg::NameWatchLive(kRowUsedOn, kTagUsedOn);
            const bool t = sg::NameWatchLive(kRowTick, kTagTick), k = sg::NameWatchLive(kRowPocket, kTagPocket);
            if (a && u && t && k) UE_LOGI("butter_churn: the watches on the churn's actions, pour and tick and on the pocket are live");
            else UE_LOGE("butter_churn: a watch is dead (action=%d usedOn=%d tick=%d pocket=%d) -- the churn is each machine's own",
                         a ? 1 : 0, u ? 1 : 0, t ? 1 : 0, k ? 1 : 0);
        }
    }
    if (IsClient() && !g_pendingAnswer.empty()) {
        for (auto it = g_pendingAnswer.begin(); it != g_pendingAnswer.end();)
            it = SendAsk(it->first, it->second, true) ? g_pendingAnswer.erase(it) : std::next(it);
    }
    if (!IsHost()) return;
    for (uint8_t slot = 1; slot < N::kMaxPeers; ++slot) {
        Slot& sl = g_slots[slot];
        sl.queue.Serve(kBudget, N::NowMs, [&](const N::ButterChurnAskPayload& p) {
            if (!Execute(*g_session, slot, p)) return N::Served::Wait;  // a wait runs nothing: no token spent
            sl.waitSaid = false;  // a consumed ask ends the wait's streak
            return N::Served::Done;
        });
    }
}

void SendJoinSnapshotForSlot(int slot) {
    if (!IsHost() || slot <= 0) return;
    const int n = ue_wrap::world_instances::Find(kChurnClass, g_churns, kCap);
    if (n >= kCap && !g_snapshotFullSaid) {
        g_snapshotFullSaid = true;
        UE_LOGW("butter_churn: HOST %d churns fill the join snapshot's bound -- a joiner may miss some (said once)", kCap);
    }
    int sent = 0;
    for (int i = 0; i < n; ++i)
        if (IsChurn(g_churns[i]) && SendState(g_churns[i], slot, 0, true)) ++sent;
    if (sent) UE_LOGI("butter_churn: HOST sent %d churns to joining slot %d", sent, slot);
}

void OnAsk(int senderSlot, const N::ButterChurnAskPayload& p) {
    if (!IsHost() || senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
    if (p.op >= kOpTaken && p.op <= kOpNotPoured) {
        const uint8_t slot = static_cast<uint8_t>(senderSlot);
        void* const churn = ChurnOfEid(p.eid);
        if (!g_session->IsSlotWorldReady(slot)) {
            Refuse(*g_session, slot, p.eid, Why::NotWorldReady, nullptr);
        } else if (!churn) {
            g_res.erase(p.eid);  // an answer for a churn that is gone ends its reservation
            Refuse(*g_session, slot, p.eid, Why::NoProp, nullptr);
        } else {
            JudgeAnswer(*g_session, slot, p.eid, p.op, churn);
        }
        return;
    }
    N::ButterChurnAskPayload copy = p;
    if (!g_slots[senderSlot].queue.Push(std::move(copy), kMaxPending))
        Refuse(*g_session, static_cast<uint8_t>(senderSlot), p.eid, Why::QueueFull, nullptr);
}

void OnState(const N::ButterChurnStatePayload& p) {
    if (!IsClient()) return;
    ++g_counts.received;
    g_counts.lastEid = p.eid;
    if (TakeState(p)) {
        g_held.erase(p.eid);  // a state taken is newer than any held for the churn
        return;
    }
    // A grant for a copy not bound or not live is answered at once with its release: the reservation holds the churn.
    if (p.granted) {
        SendAnswer(p.eid, p.granted == kGrantTake ? kOpReturned : kOpNotPoured);
        return;
    }
    Hold(p);
}

void OnBound(uint32_t eid, void* actor) {
    if (!IsClient() || !actor || g_held.empty()) return;
    const auto it = g_held.find(eid);
    if (it == g_held.end()) return;
    const N::ButterChurnStatePayload h = it->second;
    g_held.erase(it);
    TakeState(h);
}

void OnPeerLeft(uint8_t slot) {
    for (auto it = g_res.begin(); it != g_res.end();) {
        if (it->second.slot != slot) {
            ++it;
            continue;
        }
        UE_LOGI("butter_churn: HOST slot %u left holding churn eid %u's reservation -- released", static_cast<unsigned>(slot),
                it->first);
        it = g_res.erase(it);
    }
}

void OnClientWorldReady() {
    g_held.clear();
    g_pendingAnswer.clear();
    g_applying = nullptr;
    g_takeRunning = false;
    g_takeActor.Set(nullptr);
    g_tick.churn = nullptr;
}

void OnDisconnect() {
    OnClientWorldReady();
    g_res.clear();
    g_counts = Counts{};
    g_snapshotFullSaid = false;
    g_unaskedSaid = false;
}

namespace dev {

bool SeedMilk(void* churn, float milk) {
    float* const m = IsHost() && IsChurn(churn) ? FloatAt(churn, s_milk) : nullptr;
    if (!m) return false;
    *m = milk;
    return SendState(churn, -1, 0);
}

uint32_t PingEid(uint32_t token) { return 0xFFFFFF00u + (token & 0xFFu); }

bool SendPing(uint32_t token) {
    if (!g_session || !g_session->connected()) return false;
    if (IsClient()) return SendAsk(PingEid(token), 0);
    if (!IsHost()) return false;
    N::ButterChurnStatePayload p{};
    p.eid = PingEid(token);
    return g_session->SendReliable(N::ReliableKind::ButterChurnState, &p, sizeof(p));
}

void LiePoured(bool on) { g_liePoured = on; }

bool ForgeAsk(void* churn, uint8_t op) { return IsClient() && IsChurn(churn) && SendAsk(EidOf(churn), op); }

}  // namespace dev

}  // namespace coop::butter_churn_sync
