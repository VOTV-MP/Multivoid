// coop/items/atm_intent.cpp -- see coop/items/atm_intent.h.

#include "coop/items/atm_intent.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/intent_authority.h"   // IntentTarget: the asker's reach to the ATM
#include "coop/net/intent_queue.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/player/hand_carry.h"          // Pledge: the bill the client's hand holds until the host's word
#include "coop/player/hand_item.h"           // HeldItem: the host's record of the asker's hand
#include "coop/player/hand_spend.h"          // one hold of a bill pays once
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"       // PerSlotState
#include "coop/requester_feedback/requester_feedback.h"   // Scope: the ATM's hints go to the asker
#include "coop/world/balance_sync.h"         // SendCurrentToSlot: a refused withdrawal answers the host's balance

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/devices/atm.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/economy.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <cwctype>
#include <string>
#include <utility>
#include <vector>

namespace coop::atm_intent {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace sg = ue_wrap::script_gate;
namespace A  = ue_wrap::atm;

// The ATM's own withdraw (its `list` the screen's counts), the held bill's use on it, and the screen's debit.
UE_FACT_FN(kRowWithdraw, "atm_intent", L"atm_C", L"withdraw", Declared);
UE_FACT_FN(kRowUsedOn, "atm_intent", L"atm_C", L"playerUsedOn", Declared);   // atm_C declares it; its subclasses do not
UE_FACT_FN(kRowAddPoints, "atm_intent", L"lib_C", L"addPoints", Declared);
constexpr int kTagWithdraw = 0x41544D31, kTagUsedOn = 0x41544D32, kTagDebit = 0x41544D33;   // 'ATM1'..'ATM3'

constexpr float kReachUU = 300.0f;
constexpr float kFindCm = 150.0f;            // the asker's ATM is the host's nearest one within this of where it said
constexpr size_t kMaxPendingBills = 8;
constexpr uint64_t kPendingMaxAgeMs = 20000;
// A use of an ATM is a click and a withdrawal takes seconds, so the bound is only felt by a flooding client.
constexpr N::IntentBudget kBudget{2.0f, 2.0f};
constexpr size_t kMaxQueued = 8;

std::atomic<N::Session*> g_session{nullptr};
bool g_watchTried = false;           // the one attempt at the watches, made at Install
Counts g_counts;

// Why the host refused an ask, counted and said through the tally; the asker is answered with the host's state.
enum class Why : uint8_t {
    NotWorldReady, Dead, BadOp, NoAtm, NotAuthorized, NoScreen, NoBill, NoBalance, ListMismatch, CountPast, NoneCounted,
    Busy, Short, ScreenWrite, PriceTake, VerbNotRun, PaidNothing, QueueFull, Count
};
const char* WhyName(Why w) {
    switch (w) {
    case Why::NotWorldReady: return "the asker's world is not ready";
    case Why::Dead:          return "the asker's player is not alive";
    case Why::BadOp:         return "an op or a field out of its range";
    case Why::NoAtm:         return "no ATM stands there";
    case Why::NotAuthorized: return "the asker is not within reach of the ATM";
    case Why::NoScreen:      return "the ATM's screen does not read";
    case Why::NoBill:        return "the asker's hand holds no bill, or one paid already";
    case Why::NoBalance:     return "the balance does not read";
    case Why::ListMismatch:  return "the bill list is not the host's";
    case Why::CountPast:     return "a count past the list or the screen's cap";
    case Why::NoneCounted:   return "no bill counted";
    case Why::Busy:          return "the ATM is busy";
    case Why::Short:         return "the balance is short";
    case Why::ScreenWrite:   return "the screen's list could not be written";
    case Why::PriceTake:     return "the price could not be taken";
    case Why::VerbNotRun:    return "the ATM's own verb did not run";
    case Why::PaidNothing:   return "the ATM's own verb paid nothing";
    case Why::QueueFull:     return "the asker's queue is full";
    case Why::Count:         break;
    }
    return "?";
}
N::RefusalTally g_tally{"atm_intent"};
uint32_t g_refused[static_cast<size_t>(Why::Count)] = {};

// One asker: its queued asks with their bucket, and the latch that clears with its occupant.
struct Slot {
    N::IntentQueue<N::AtmAskPayload> queue;
    bool waitSaid = false;
};
coop::roster_ledger::PerSlotState<Slot> g_slots;

// A deposit asked: the hand_carry pledge of the bill in hand, which the host's grant consumes through hand_carry.
struct PendingBill {
    uint32_t nonce;
    coop::hand_carry::Pledge pledge;
    uint64_t atMs;
};
std::vector<PendingBill> g_pending;
uint32_t g_nextNonce = 0;

// The forge arm's red: a withdrawal's bill list is not checked against the host's own.
bool ListCheckOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::atm_list_check_off);
    return off;
}

// The twice arm's red: a hold of a bill pays as often as it is asked.
bool SpendOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::atm_spend_off);
    return off;
}

bool LaneOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::atm_intent_off);
    return off;
}

N::Session* Client() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == N::Role::Client ? s : nullptr;
}

uint32_t NamesHash(const std::vector<A::Bill>& bills) {
    uint32_t h = 2166136261u;
    for (const A::Bill& b : bills) {
        for (const wchar_t ch : R::ToString(b.name)) {
            h ^= static_cast<uint8_t>(std::towlower(ch));
            h *= 16777619u;
        }
        h ^= 0xFFu;   // a separator, so "ab"+"c" is not "a"+"bc"
        h *= 16777619u;
    }
    return h;
}

bool InList(const std::vector<A::Bill>& bills, const std::wstring& name) {
    for (const A::Bill& b : bills)
        if (_wcsicmp(R::ToString(b.name).c_str(), name.c_str()) == 0) return true;
    return false;
}

void Locate(void* atm, N::AtmAskPayload& p) {
    ue_wrap::FVector at{};
    E::TryGetActorLocation(atm, at);
    p.atX = at.X;
    p.atY = at.Y;
    p.atZ = at.Z;
}

bool Send(N::Session& s, const N::AtmAskPayload& p) { return s.SendReliableToSlot(0, N::ReliableKind::AtmAsk, &p, sizeof(p)); }

// ---- the client's gates ----

// The ATM's withdraw on a client: cancelled whatever the send returns, so this copy is never busy and spawns no bill, and
// its `list` (the screen's counts) is asked of the host, whose own withdraw shows the hint and makes the bills.
sg::Verdict OnWithdrawPre(const sg::Call& c) {
    N::Session* const s = Client();
    if (!s || !c.locals || !A::IsAtm(c.object)) return sg::Verdict::Run;
    void* const atm = c.object;
    static R::ParamOffset sList{L"list"};
    const int32_t ol = sList.Of(c.function);
    std::vector<A::Bill> bills;
    int32_t total = 0;
    if (ol >= 0 && A::ReadBillMap(c.locals + ol, bills, N::kAtmMaxBills))
        for (const A::Bill& b : bills) total += b.count > 0 ? b.count : 0;
    if (total == 0 || bills.empty()) {
        UE_LOGI("atm_intent: CLIENT a withdraw with no bill counted (or a list that does not read) -- cancelled, nothing asked");
        return sg::Verdict::Cancel;
    }
    N::AtmAskPayload p{};
    Locate(atm, p);
    p.op = static_cast<uint8_t>(N::AtmOp::Withdraw);
    p.billCount = static_cast<uint8_t>(bills.size());
    p.namesHash = NamesHash(bills);
    for (size_t i = 0; i < bills.size(); ++i)
        p.counts[i] = static_cast<uint8_t>(bills[i].count < 0 ? 0 : bills[i].count > N::kAtmMaxCount ? N::kAtmMaxCount : bills[i].count);
    const bool sent = Send(*s, p);
    ++g_counts.withdrawsAsked;
    UE_LOGI("atm_intent: CLIENT a withdrawal of %d bill(s) asked of the host (sent=%d)", total, sent ? 1 : 0);
    return sg::Verdict::Cancel;
}

// A bill of the screen's list used on an ATM is asked of the host and stays in hand until it answers.
sg::Verdict OnUsedOnPre(const sg::Call& c) {
    N::Session* const s = Client();
    if (!s || !c.locals || !A::IsAtm(c.object)) return sg::Verdict::Run;
    static R::ParamOffset sName{L"holdPropName"}, sObject{L"holdObject"};
    const int32_t on = sName.Of(c.function), oo = sObject.Of(c.function);
    if (on < 0 || oo < 0) return sg::Verdict::Run;
    const std::wstring name = R::ToString(*reinterpret_cast<const R::FName*>(c.locals + on));
    std::vector<A::Bill> bills;
    if (!A::ReadScreenBills(A::Screen(c.object), bills, N::kAtmMaxBills) || !InList(bills, name)) return sg::Verdict::Run;
    void* const bill = *reinterpret_cast<void* const*>(c.locals + oo);
    if (!bill || !R::IsLive(bill)) return sg::Verdict::Run;
    const uint64_t now = N::NowMs();
    for (size_t i = 0; i < g_pending.size();) {
        if (now - g_pending[i].atMs > kPendingMaxAgeMs || !g_pending[i].pledge.actor.Alive())
            g_pending.erase(g_pending.begin() + static_cast<std::ptrdiff_t>(i));
        else ++i;
    }
    for (const PendingBill& p : g_pending)
        if (p.pledge.actor.Is(bill)) return sg::Verdict::Cancel;   // asked already
    if (g_pending.size() >= kMaxPendingBills) return sg::Verdict::Cancel;
    if (++g_nextNonce == 0) ++g_nextNonce;
    N::AtmAskPayload p{};
    Locate(c.object, p);
    p.op = static_cast<uint8_t>(N::AtmOp::Deposit);
    p.nonce = g_nextNonce;
    if (!Send(*s, p)) return sg::Verdict::Cancel;
    g_pending.push_back(PendingBill{g_nextNonce, {}, now});
    g_pending.back().pledge.actor.Set(bill);
    g_pending.back().pledge.cls = R::ClassNameOf(bill);
    g_pending.back().pledge.name = name;
    ++g_counts.depositsAsked;
    UE_LOGI("atm_intent: CLIENT a bill '%ls' put in an ATM -- asked of the host (#%u)", name.c_str(), g_nextNonce);
    return sg::Verdict::Cancel;
}

// The screen's own debit of a withdrawal (lib_C::addPoints from ui_atm_C's button) is cancelled: the host takes the price
// when it runs the withdrawal and its balance row tells this client. An ATM still busy with this client's last withdrawal
// never starts the new one, and its debit would otherwise stay on this client's mirror, asked of no one.
sg::Verdict OnDebitPre(const sg::Call& c) {
    if (!Client() || !c.callerObject || !c.locals) return sg::Verdict::Run;
    if (R::ToString(R::NameOf(R::ClassOf(c.callerObject))) != L"ui_atm_C") return sg::Verdict::Run;
    static R::ParamOffset sAdd{L"Add"};
    const int32_t oa = sAdd.Of(c.function);
    int32_t add = 0;
    if (oa >= 0) std::memcpy(&add, c.locals + oa, sizeof(add));
    if (add >= 0) return sg::Verdict::Run;
    ++g_counts.debitsCancelled;
    UE_LOGI("atm_intent: CLIENT the ATM screen's own debit of %d is the host's to take -- cancelled here", -add);
    return sg::Verdict::Cancel;
}

void WatchVerb(const ue_wrap::facts::Function& row, int tag, sg::PreFn pre, const char* what) {
    if (sg::WatchName(row, tag, pre, nullptr)) UE_LOGI("atm_intent: %ls is watched", row.Name());
    else UE_LOGE("atm_intent: the gate took no watch on %ls -- %s", row.Name(), what);
}

// ---- the host ----

struct Near {
    ue_wrap::FVector at;
    void* best;
    float bestCm2;
};

void* FindAtm(const N::AtmAskPayload& p) {
    void* const cls = ue_wrap::object_index::ClassByName(L"atm_C");
    if (!cls) return nullptr;
    Near n{{p.atX, p.atY, p.atZ}, nullptr, kFindCm * kFindCm};
    ue_wrap::object_index::ForEachInstanceOfKind(cls, [](void* ctx, void* obj, int32_t) {
        auto* const q = static_cast<Near*>(ctx);
        ue_wrap::FVector at{};
        if (!A::IsAtm(obj) || R::NameStartsWith(R::NameOf(obj), L"Default__") || !E::TryGetActorLocation(obj, at)) return;
        const float dx = at.X - q->at.X, dy = at.Y - q->at.Y, dz = at.Z - q->at.Z;
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 < q->bestCm2) {
            q->bestCm2 = d2;
            q->best = obj;
        }
    }, &n);
    return n.best;
}

void Answer(N::Session& s, uint8_t slot, uint32_t nonce, bool granted) {
    N::AtmAnswerPayload a{};
    a.nonce = nonce;
    a.granted = granted ? 1 : 0;
    s.SendReliableToSlot(slot, N::ReliableKind::AtmAnswer, &a, sizeof(a));
}

// Counted, said through the tally, and answered with the host's state: a deposit's refusal (the bill stays in hand), or
// a withdrawal's balance, which undoes the debit the asker's screen may have made.
void Refuse(N::Session& s, uint8_t slot, const N::AtmAskPayload& p, Why why) {
    ++g_counts.refused;
    ++g_refused[static_cast<size_t>(why)];
    g_tally.Note(slot, WhyName(why), std::chrono::steady_clock::now());
    if (p.op == static_cast<uint8_t>(N::AtmOp::Deposit)) Answer(s, slot, p.nonce, false);
    else coop::balance_sync::SendCurrentToSlot(slot);
}

void Deposit(N::Session& s, uint8_t slot, const N::AtmAskPayload& p, void* atm, void* body) {
    coop::hand_item::ApplyOwedNow(s, slot);
    const std::wstring held = coop::hand_item::HeldItem(slot);
    std::vector<A::Bill> bills;
    if (!A::ReadScreenBills(A::Screen(atm), bills, N::kAtmMaxBills)) return Refuse(s, slot, p, Why::NoScreen);
    // One hold pays once: an ask that overtakes the client's empty hand would be paid again.
    const std::wstring cls = coop::hand_item::HeldClass(slot);
    if (!InList(bills, held) || (!SpendOff() && coop::hand_spend::Left(slot, 1) == 0)) return Refuse(s, slot, p, Why::NoBill);
    int32_t before = 0, after = 0;
    if (!ue_wrap::economy::ReadPoints(&before)) return Refuse(s, slot, p, Why::NoBalance);
    bool ran = false;
    {
        coop::requester_feedback::Scope scope(slot, 0);
        ran = A::DepositAs(atm, body, held);
    }
    if (!ran) return Refuse(s, slot, p, Why::VerbNotRun);
    if (!ue_wrap::economy::ReadPoints(&after) || after <= before) return Refuse(s, slot, p, Why::PaidNothing);
    coop::hand_spend::Spend(slot, cls.c_str(), 1);
    ++g_counts.depositsPaid;
    g_counts.depositedPoints += after - before;
    UE_LOGI("atm_intent: HOST slot %u's bill '%ls' paid %+d", static_cast<unsigned>(slot), held.c_str(), after - before);
    Answer(s, slot, p.nonce, true);
}

void Withdraw(N::Session& s, uint8_t slot, const N::AtmAskPayload& p, void* atm) {
    void* const screen = A::Screen(atm);
    std::vector<A::Bill> bills;
    if (!A::ReadScreenBills(screen, bills, N::kAtmMaxBills)) return Refuse(s, slot, p, Why::NoScreen);
    if (p.billCount != bills.size() || (!ListCheckOff() && p.namesHash != NamesHash(bills))) return Refuse(s, slot, p, Why::ListMismatch);
    std::vector<int32_t> counts(bills.size(), 0);
    int32_t total = 0, cost = 0;
    for (size_t i = 0; i < N::kAtmMaxBills; ++i) {
        if (i >= bills.size()) {
            if (p.counts[i] != 0) return Refuse(s, slot, p, Why::CountPast);
            continue;
        }
        if (p.counts[i] > N::kAtmMaxCount) return Refuse(s, slot, p, Why::CountPast);
        int32_t each = 0;
        if (!A::BillCost(screen, static_cast<int32_t>(i), each) || each < 0) return Refuse(s, slot, p, Why::NoScreen);
        counts[i] = p.counts[i];
        total += counts[i];
        cost += each * counts[i];
    }
    if (total == 0) return Refuse(s, slot, p, Why::NoneCounted);
    if (A::IsBusy(atm)) return Refuse(s, slot, p, Why::Busy);
    int32_t points = 0;
    if (!ue_wrap::economy::ReadPoints(&points)) return Refuse(s, slot, p, Why::NoBalance);
    if (cost > points) return Refuse(s, slot, p, Why::Short);
    std::vector<int32_t> own;
    for (const A::Bill& b : bills) own.push_back(b.count);
    if (!A::WriteScreenCounts(screen, counts, N::kAtmMaxBills)) return Refuse(s, slot, p, Why::ScreenWrite);
    if (!ue_wrap::economy::AddPoints(-cost)) {
        A::WriteScreenCounts(screen, own, N::kAtmMaxBills);
        return Refuse(s, slot, p, Why::PriceTake);
    }
    bool ran = false;
    {
        coop::requester_feedback::Scope scope(slot, 0);
        ran = A::WithdrawScreenList(atm, screen);
    }
    A::WriteScreenCounts(screen, own, N::kAtmMaxBills);   // the host's own screen keeps what it counted
    if (!ran) {
        ue_wrap::economy::AddPoints(cost);
        return Refuse(s, slot, p, Why::VerbNotRun);
    }
    ++g_counts.withdrawsRun;
    g_counts.withdrawnPoints += cost;
    UE_LOGI("atm_intent: HOST ran slot %u's withdrawal of %d bill(s) for %d points", static_cast<unsigned>(slot), total, cost);
}

// False keeps the ask at its asker's queue head: the host has no body for the asker yet (its first pose has not arrived),
// so its reach cannot be measured. Everything else is run or refused, and consumed.
bool Execute(N::Session& s, const N::AtmAskPayload& p, uint8_t slot) {
    if (!s.IsSlotWorldReady(slot)) return Refuse(s, slot, p, Why::NotWorldReady), true;
    // A dead asker is refused; one the host has no puppet for yet waits, as for its body below.
    const coop::players::PuppetLife life = coop::players::Registry::Get().LifeOf(slot);
    if (life == coop::players::PuppetLife::Dead) return Refuse(s, slot, p, Why::Dead), true;
    if (life == coop::players::PuppetLife::None) return false;
    void* const atm = FindAtm(p);
    if (!atm) return Refuse(s, slot, p, Why::NoAtm), true;
    const EL::IntentSubject sub = EL::IntentTarget::ForClientIntent(s, slot, kReachUU).Authorize(atm);
    if (sub.outcome == EL::IntentOutcome::NoBody) {
        if (!g_slots[slot].waitSaid) {
            g_slots[slot].waitSaid = true;
            UE_LOGI("atm_intent: HOST slot %u's asks wait: the host has no body for it yet", static_cast<unsigned>(slot));
        }
        return false;
    }
    if (!sub) return Refuse(s, slot, p, Why::NotAuthorized), true;
    if (p.op == static_cast<uint8_t>(N::AtmOp::Withdraw)) {
        Withdraw(s, slot, p, atm);
        return true;
    }
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
    void* const body = rp ? rp->GetActor() : nullptr;
    if (!body) return Refuse(s, slot, p, Why::NotAuthorized), true;
    Deposit(s, slot, p, atm, body);
    return true;
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watchTried || LaneOff()) return;
    g_watchTried = true;
    WatchVerb(kRowWithdraw, kTagWithdraw, &OnWithdrawPre, "a client's ATM withdrawal runs on its own copy only");
    WatchVerb(kRowUsedOn, kTagUsedOn, &OnUsedOnPre, "a client's ATM deposit runs on its own copy only");
    WatchVerb(kRowAddPoints, kTagDebit, &OnDebitPre, "a client's ATM screen takes the price off its own copy too");
}

void Tick(N::Session& session) {
    if (LaneOff()) return;
    if (!session.running() || session.role() != N::Role::Host) return;
    for (uint8_t slot = 1; slot < N::kMaxPeers; ++slot) {
        Slot& sl = g_slots[slot];
        sl.queue.Serve(kBudget, N::NowMs, [&](const N::AtmAskPayload& p) {
            if (!Execute(session, p, slot)) return N::Served::Wait;
            sl.waitSaid = false;
            return N::Served::Done;
        });
    }
    g_tally.Flush(std::chrono::steady_clock::now());
}

void OnAsk(N::Session& session, const N::AtmAskPayload& p, uint8_t senderSlot) {
    UE_ASSERT_GAME_THREAD("atm_intent::OnAsk");
    if (session.role() != N::Role::Host || senderSlot < 1 || senderSlot >= N::kMaxPeers) return;
    // Every ranged field before the queue: the op, the list's length, each count and the place.
    const bool deposit = p.op == static_cast<uint8_t>(N::AtmOp::Deposit);
    const bool withdraw = p.op == static_cast<uint8_t>(N::AtmOp::Withdraw);
    bool countsOk = true;
    for (size_t i = 0; i < N::kAtmMaxBills; ++i) countsOk = countsOk && p.counts[i] <= N::kAtmMaxCount && (withdraw || p.counts[i] == 0);
    if ((!deposit && !withdraw) || (withdraw && (p.billCount == 0 || p.billCount > N::kAtmMaxBills)) ||
        (deposit && p.billCount != 0) || !countsOk || !std::isfinite(p.atX) || !std::isfinite(p.atY) || !std::isfinite(p.atZ))
        return Refuse(session, senderSlot, p, Why::BadOp);
    N::AtmAskPayload copy = p;
    if (!g_slots[senderSlot].queue.Push(std::move(copy), kMaxQueued)) Refuse(session, senderSlot, p, Why::QueueFull);
}

void OnAnswer(const N::AtmAnswerPayload& p) {
    for (auto it = g_pending.begin(); it != g_pending.end(); ++it) {
        if (it->nonce != p.nonce) continue;
        const coop::hand_carry::Pledge pledge = it->pledge;
        g_pending.erase(it);
        if (!p.granted) {
            ++g_counts.depositsRefused;
            UE_LOGI("atm_intent: CLIENT the host refused the bill -- it stays in hand");
            return;
        }
        // The host's grant is the consumed word: hand_carry destroys the pledged bill if the hand still holds it.
        const bool spent = coop::hand_carry::OnConsumed(pledge);
        if (spent) ++g_counts.billsSpent;
        UE_LOGI("atm_intent: CLIENT the host paid the bill -- spent here %d", spent ? 1 : 0);
        return;
    }
    UE_LOGW("atm_intent: CLIENT an ATM answer #%u matches no bill asked", p.nonce);
}

void OnDisconnect() {
    if (g_counts.withdrawsAsked || g_counts.depositsAsked || g_counts.withdrawsRun || g_counts.depositsPaid || g_counts.refused)
        UE_LOGI("atm_intent: session end -- withdrawals asked %u run %u (%d points), deposits asked %u paid %u, bills spent %u, refused %u",
                g_counts.withdrawsAsked, g_counts.withdrawsRun, g_counts.withdrawnPoints, g_counts.depositsAsked,
                g_counts.depositsPaid, g_counts.billsSpent, g_counts.refused);
    g_counts = Counts{};
    g_pending.clear();
    g_nextNonce = 0;
    g_tally.Clear();
    for (uint32_t& n : g_refused) n = 0;
}

Counts Read() { return g_counts; }

}  // namespace coop::atm_intent
