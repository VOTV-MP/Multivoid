// coop/items/atm_intent.cpp -- see coop/items/atm_intent.h.

#include "coop/items/atm_intent.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/intent_authority.h"   // IntentTarget: the asker's reach to the ATM
#include "coop/items/money_counts.h"         // the bill must be one the host counts for the asker
#include "coop/net/intent_queue.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/session.h"
#include "coop/player/hand_carry.h"          // Pledge: the bill the client's hand holds until the host's word
#include "coop/player/hand_item.h"           // HeldItem: the host's record of the asker's hand
#include "coop/player/hand_spend.h"          // one hold of a bill pays once, charged at the asker's word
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
#include "ue_wrap/engine/world_identity.h"   // a grant ends with its world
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
// A use of an ATM is a click and a withdrawal takes seconds, so the bound is only felt by a flooding client.
constexpr N::IntentBudget kBudget{2.0f, 2.0f};
constexpr size_t kMaxQueued = 8;

std::atomic<N::Session*> g_session{nullptr};
bool g_watchTried = false;           // the one attempt at the watches, made at Install
Counts g_counts;

// Why the host refused an ask, or ended one unpaid, counted and said through the tally.
enum class Why : uint8_t {
    Dead, BadOp, NoAtm, NotAuthorized, NoScreen, NoBill, NoBalance, ListMismatch, CountPast, NoneCounted,
    Busy, Short, ScreenWrite, PriceTake, VerbNotRun, PaidNothing, QueueFull, StrayWord, NewWorld, PayFailed, NotCounted, Count
};
const char* WhyName(Why w) {
    switch (w) {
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
    case Why::PaidNothing:   return "the bill pays nothing";
    case Why::QueueFull:     return "the asker's queue is full";
    case Why::StrayWord:     return "a word for no open grant";
    case Why::NewWorld:      return "the world changed under a grant";
    case Why::PayFailed:     return "a destroyed bill could not be paid";
    case Why::NotCounted:    return "the host counts no such bill for the asker";
    case Why::Count:         break;
    }
    return "?";
}
N::RefusalTally g_tally{"atm_intent"};
uint32_t g_refused[static_cast<size_t>(Why::Count)] = {};

// The asker's hand as the host held it when its deposit arrived.
struct HandAt {
    std::wstring item, cls;   // the name the hold slot holds it under, and its class; both empty for an empty hand
    uint32_t gen = 0;         // the hold's number (hand_item::HoldGeneration)
};
struct Asked {
    N::AtmAskPayload p{};
    HandAt hand;              // a deposit's
};
// A deposit agreed and not yet paid: paid, or not, at the asker's word.
struct Grant {
    bool open = false;
    uint32_t nonce = 0;
    ue_wrap::CachedObjRef atm;
    std::wstring item;
    uint32_t gen = 0;
    int32_t price = 0;
    uint32_t world = 0;       // world_identity::Generation at the grant: in another world it ends unpaid
};

// One asker: its queued asks with their bucket, its open grant, and the latch. All clear with its occupant.
struct Slot {
    N::IntentQueue<Asked> queue;
    Grant grant;
    bool waitSaid = false;
};
coop::roster_ledger::PerSlotState<Slot> g_slots;

// A deposit asked: the hand_carry pledge of the bill in hand, which the host's grant consumes through hand_carry. It ends at
// its answer or with the session.
struct PendingBill {
    uint32_t nonce;
    coop::hand_carry::Pledge pledge;
};
std::vector<PendingBill> g_pending;
uint32_t g_nextNonce = 0;
std::vector<N::AtmAskPayload> g_owedWords;  // CLIENT: the words a send refused, sent again until each goes, oldest first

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

// The stow arm's red: a deposit is paid as it is agreed, before the asker's word.
bool PayAtGrant() {
    static const bool on = coop::config::ResolveFlag(coop::config_registry::rows::atm_pay_at_grant);
    return on;
}

// The busy arm's red: a withdrawal is taken while the ATM is still on the one before.
bool BusyOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::atm_busy_off);
    return off;
}

// The short arm's red: a withdrawal the balance does not cover is run.
bool ShortOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::atm_short_off);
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

// The index of the bill named `name` in the screen's list, -1 when it lists none.
int32_t IndexIn(const std::vector<A::Bill>& bills, const std::wstring& name) {
    for (size_t i = 0; i < bills.size(); ++i)
        if (R::NameEquals(bills[i].name, name.c_str())) return static_cast<int32_t>(i);
    return -1;
}

void Locate(void* atm, N::AtmAskPayload& p) {
    ue_wrap::FVector at{};
    E::TryGetActorLocation(atm, at);
    p.atX = at.X;
    p.atY = at.Y;
    p.atZ = at.Z;
}

bool Send(N::Session& s, const N::AtmAskPayload& p) { return s.SendReliableToSlot(0, N::ReliableKind::AtmAsk, &p, sizeof(p)); }

// CLIENT: the word that ends a grant: whether the bill was destroyed here. The host waits on it with the unit it holds back,
// so one that cannot go now is kept and sent again at the next tick (SendOwedWords), behind any older one.
void SendWord(N::Session& s, uint32_t nonce, bool destroyed) {
    N::AtmAskPayload p{};
    p.op = static_cast<uint8_t>(N::AtmOp::Spent);
    p.billCount = destroyed ? 1 : 0;
    p.nonce = nonce;
    if (g_owedWords.empty() && Send(s, p)) return;
    g_owedWords.push_back(p);
    UE_LOGW("atm_intent: CLIENT the word for grant #%u was not sent -- kept, and sent again", nonce);
}

void SendOwedWords(N::Session& s) {
    while (!g_owedWords.empty() && Send(s, g_owedWords.front())) g_owedWords.erase(g_owedWords.begin());
}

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
    for (size_t i = 0; i < bills.size(); ++i) {
        const int32_t n = bills[i].count;
        p.counts[i] = static_cast<uint8_t>(n < 0 ? 0 : n > N::kAtmMaxCount ? N::kAtmMaxCount : n);
    }
    const bool sent = Send(*s, p);
    ++g_counts.withdrawsAsked;
    UE_LOGI("atm_intent: CLIENT a withdrawal of %d bill(s) asked of the host (sent=%d)", total, sent ? 1 : 0);
    return sg::Verdict::Cancel;
}

// A bill of the screen's list used on an ATM is asked of the host and stays in hand until it answers; on a grant this peer
// destroys it and says so.
sg::Verdict OnUsedOnPre(const sg::Call& c) {
    N::Session* const s = Client();
    if (!s || !c.locals || !A::IsAtm(c.object)) return sg::Verdict::Run;
    static R::ParamOffset sName{L"holdPropName"}, sObject{L"holdObject"};
    const int32_t on = sName.Of(c.function), oo = sObject.Of(c.function);
    if (on < 0 || oo < 0) return sg::Verdict::Run;
    const std::wstring name = R::ToString(*reinterpret_cast<const R::FName*>(c.locals + on));
    std::vector<A::Bill> bills;
    if (!A::ReadScreenBills(A::Screen(c.object), bills, N::kAtmMaxBills) || IndexIn(bills, name) < 0) return sg::Verdict::Run;
    void* const bill = *reinterpret_cast<void* const*>(c.locals + oo);
    if (!bill || !R::IsLive(bill)) return sg::Verdict::Run;
    for (const PendingBill& p : g_pending)
        if (p.pledge.actor.Is(bill)) return sg::Verdict::Cancel;   // asked already
    if (g_pending.size() >= kMaxPendingBills) return sg::Verdict::Cancel;
    if (++g_nextNonce == 0) ++g_nextNonce;
    N::AtmAskPayload p{};
    Locate(c.object, p);
    p.op = static_cast<uint8_t>(N::AtmOp::Deposit);
    p.nonce = g_nextNonce;
    // The hold goes on the one ordered lane ahead of the ask: a bill taken up and used within one tick is known to the host.
    if (coop::hand_item::IsLocalHandViewActor(bill))
        coop::hand_item::AnnounceHeldNow(*s, coop::players::Registry::Get().Local(), bill);
    if (!Send(*s, p)) return sg::Verdict::Cancel;
    g_pending.push_back(PendingBill{g_nextNonce, {}});
    g_pending.back().pledge.actor.Set(bill);
    g_pending.back().pledge.cls = R::ClassNameOf(bill);
    g_pending.back().pledge.name = name;
    ++g_counts.depositsAsked;
    UE_LOGI("atm_intent: CLIENT a bill '%ls' put in an ATM -- asked of the host (#%u)", name.c_str(), g_nextNonce);
    return sg::Verdict::Cancel;
}

// The screen's own debit of a withdrawal (lib_C::addPoints from ui_atm_C's button) is cancelled: the host takes the price
// when it runs the withdrawal and its balance row tells this client.
sg::Verdict OnDebitPre(const sg::Call& c) {
    if (!Client() || !c.callerObject || !c.locals) return sg::Verdict::Run;
    if (!R::NameEquals(R::NameOf(R::ClassOf(c.callerObject)), L"ui_atm_C")) return sg::Verdict::Run;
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

// Counted and said through the tally.
void Drop(uint8_t slot, Why why) {
    ++g_counts.refused;
    ++g_refused[static_cast<size_t>(why)];
    g_tally.Note(slot, WhyName(why), std::chrono::steady_clock::now());
}

// Drop, and the asker is answered with the host's state: a deposit's refusal (the bill stays in hand), or a withdrawal's
// balance, which undoes the debit the asker's screen may have made. An ask the host judged is also heard: the asker's own
// ATM ran nothing, so it plays the game's refusal sound for it.
void Refuse(N::Session& s, uint8_t slot, const N::AtmAskPayload& p, Why why) {
    Drop(slot, why);
    if (p.op == static_cast<uint8_t>(N::AtmOp::Deposit)) Answer(s, slot, p.nonce, false);
    else coop::balance_sync::SendCurrentToSlot(slot);
    if (why != Why::BadOp && why != Why::QueueFull && why != Why::Dead) coop::requester_feedback::Deny(s, slot);
}

// The asker destroyed the bill: its hold is charged, and the ATM's own deposit runs for the asker's puppet.
void Pay(uint8_t slot, const Grant& g) {
    // The bill is destroyed, paid or not, so the reserved unit is gone with it.
    coop::money_counts::PayReserved(slot, "a bill taken at an ATM");
    if (!SpendOff() && !coop::hand_spend::SpendOf(slot, g.gen, 1)) return Drop(slot, Why::NoBill);
    void* const atm = g.atm.Get();
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
    void* const body = rp ? rp->GetActor() : nullptr;
    int32_t before = 0, after = 0;
    bool rose = false;
    if (atm && body && ue_wrap::economy::ReadPoints(&before)) {
        {
            coop::requester_feedback::Scope scope(slot, 0);
            A::DepositAs(atm, body, g.item);
        }
        rose = ue_wrap::economy::ReadPoints(&after) && after > before;
    }
    // The bill is destroyed already: a deposit that could not run is credited by the agreed price.
    if (!rose && !ue_wrap::economy::AddPoints(g.price)) {
        UE_LOGW("atm_intent: HOST slot %u's destroyed bill '%ls' could not be paid its %d", static_cast<unsigned>(slot),
                g.item.c_str(), g.price);
        return Drop(slot, Why::PayFailed);
    }
    const int32_t paid = rose ? after - before : g.price;
    ++g_counts.depositsPaid;
    if (rose) ++g_counts.paidByAtm;
    g_counts.depositedPoints += paid;
    UE_LOGI("atm_intent: HOST slot %u's bill '%ls' paid %+d (%ls)", static_cast<unsigned>(slot), g.item.c_str(), paid,
            rose ? L"by the ATM" : L"by the agreed price");
}

// A deposit's judge: the noted bill of the screen's list, its hold unspent. Nothing is charged or paid before the asker's
// word; the grant is kept until then.
void Agree(N::Session& s, uint8_t slot, const Asked& a, void* atm) {
    void* const screen = A::Screen(atm);
    std::vector<A::Bill> bills;
    if (!A::ReadScreenBills(screen, bills, N::kAtmMaxBills)) return Refuse(s, slot, a.p, Why::NoScreen);
    const int32_t at = IndexIn(bills, a.hand.item);
    if (at < 0 || coop::hand_spend::LeftOf(slot, a.hand.gen, 1) == 0) return Refuse(s, slot, a.p, Why::NoBill);
    int32_t price = 0;
    if (!A::BillCost(screen, at, price)) return Refuse(s, slot, a.p, Why::NoScreen);
    if (price <= 0) return Refuse(s, slot, a.p, Why::PaidNothing);
    // One unit of the bill's name is held back for this agreement, until the asker's word says what became of the bill.
    if (!coop::money_counts::Reserve(slot, a.hand.item, "the ATM")) return Refuse(s, slot, a.p, Why::NotCounted);
    Grant& g = g_slots[slot].grant;
    g.open = true;
    g.nonce = a.p.nonce;
    g.atm.Set(atm);
    g.item = a.hand.item;
    g.gen = a.hand.gen;
    g.price = price;
    g.world = ue_wrap::world_identity::Generation();
    ++g_counts.granted;
    UE_LOGI("atm_intent: HOST slot %u's bill '%ls' (%ls) agreed at %d (#%u) -- paid on its word", static_cast<unsigned>(slot),
            g.item.c_str(), a.hand.cls.c_str(), price, g.nonce);
    if (PayAtGrant()) {
        Pay(slot, g);
        g = Grant{};
    }
    Answer(s, slot, a.p.nonce, true);
}

// The asker's word on a grant, taken as it arrives: the grant ends here whatever follows.
void OnWord(uint8_t slot, const N::AtmAskPayload& p) {
    Grant& open = g_slots[slot].grant;
    if (p.billCount > 1 || !open.open || open.nonce != p.nonce) return Drop(slot, Why::StrayWord);
    const Grant g = open;
    open = Grant{};
    if (g.world != ue_wrap::world_identity::Generation()) {
        coop::money_counts::ReturnReserved(slot, "the world changed under the agreement");
        return Drop(slot, Why::NewWorld);
    }
    if (p.billCount == 0) {
        coop::money_counts::ReturnReserved(slot, "the bill was kept");
        ++g_counts.keptBills;
        UE_LOGI("atm_intent: HOST slot %u kept its bill '%ls' (#%u) -- nothing charged, nothing paid", static_cast<unsigned>(slot),
                g.item.c_str(), g.nonce);
        return;
    }
    Pay(slot, g);
}

void Withdraw(N::Session& s, uint8_t slot, const N::AtmAskPayload& p, void* atm) {
    void* const screen = A::Screen(atm);
    std::vector<A::Bill> bills;
    if (!A::ReadScreenBills(screen, bills, N::kAtmMaxBills)) return Refuse(s, slot, p, Why::NoScreen);
    if (p.billCount != bills.size() || (!ListCheckOff() && p.namesHash != NamesHash(bills)))
        return Refuse(s, slot, p, Why::ListMismatch);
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
    if (!BusyOff() && A::IsBusy(atm)) return Refuse(s, slot, p, Why::Busy);
    int32_t points = 0;
    if (!ue_wrap::economy::ReadPoints(&points)) return Refuse(s, slot, p, Why::NoBalance);
    if (!ShortOff() && cost > points) return Refuse(s, slot, p, Why::Short);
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
    // The ATM says it has finished from a latent action's end, after the scope above is gone.
    coop::requester_feedback::ForwardNextResumed(atm, slot, 0);
    ++g_counts.withdrawsRun;
    g_counts.withdrawnPoints += cost;
    UE_LOGI("atm_intent: HOST ran slot %u's withdrawal of %d bill(s) for %d points", static_cast<unsigned>(slot), total, cost);
}

// False keeps the ask at its asker's queue head: the asker's world is not ready, the feedback seams do not stand yet (what
// the ATM says would land on the host), a deposit waits on the word of the one before it, or the host has no body for the
// asker yet (its first pose has not arrived), so its reach cannot be measured. Everything else is run, agreed or refused,
// and consumed. A refusal is never sent to a world that is not ready: it is lost.
bool Execute(N::Session& s, const Asked& a, uint8_t slot) {
    const N::AtmAskPayload& p = a.p;
    if (!s.IsSlotWorldReady(slot)) return false;
    if (!coop::requester_feedback::Ready() && !coop::requester_feedback::Refused()) return false;
    const bool deposit = p.op == static_cast<uint8_t>(N::AtmOp::Deposit);
    if (deposit) {
        Grant& g = g_slots[slot].grant;
        if (g.open && g.world != ue_wrap::world_identity::Generation()) {
            g = Grant{};
            coop::money_counts::ReturnReserved(slot, "the world changed under the agreement");
            Drop(slot, Why::NewWorld);
        }
        if (g.open) return false;
    }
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
    if (deposit) Agree(s, slot, a, atm);
    else Withdraw(s, slot, p, atm);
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
    if (LaneOff() || !session.running()) return;
    if (session.role() == N::Role::Client) return SendOwedWords(session);
    if (session.role() != N::Role::Host) return;
    for (uint8_t slot = 1; slot < N::kMaxPeers; ++slot) {
        Slot& sl = g_slots[slot];
        sl.queue.Serve(kBudget, N::NowMs, [&](const Asked& a) {
            if (!Execute(session, a, slot)) return N::Served::Wait;
            sl.waitSaid = false;
            return N::Served::Done;
        });
    }
    g_tally.Flush(std::chrono::steady_clock::now());
}

void OnAsk(N::Session& session, const N::AtmAskPayload& p, uint8_t senderSlot) {
    UE_ASSERT_GAME_THREAD("atm_intent::OnAsk");
    if (session.role() != N::Role::Host || senderSlot < 1 || senderSlot >= N::kMaxPeers) return;
    // A word is never queued: it would stand behind the deposit that waits for it.
    if (p.op == static_cast<uint8_t>(N::AtmOp::Spent)) return OnWord(senderSlot, p);
    // Every ranged field before the queue: the op, the list's length, each count and the place.
    const bool deposit = p.op == static_cast<uint8_t>(N::AtmOp::Deposit);
    const bool withdraw = p.op == static_cast<uint8_t>(N::AtmOp::Withdraw);
    bool countsOk = true;
    for (size_t i = 0; i < N::kAtmMaxBills; ++i)
        countsOk = countsOk && p.counts[i] <= N::kAtmMaxCount && (withdraw || p.counts[i] == 0);
    if ((!deposit && !withdraw) || (withdraw && (p.billCount == 0 || p.billCount > N::kAtmMaxBills)) ||
        (deposit && p.billCount != 0) || !countsOk || !std::isfinite(p.atX) || !std::isfinite(p.atY) || !std::isfinite(p.atZ))
        return Refuse(session, senderSlot, p, Why::BadOp);
    Slot& sl = g_slots[senderSlot];
    if (sl.queue.size() >= kMaxQueued) return Refuse(session, senderSlot, p, Why::QueueFull);
    Asked a{p, {}};
    if (deposit) {
        // The hand is noted with the ask: the hold announced ahead of it on the one ordered lane. A hand state still owed past
        // the debt is not applied, so the hold ahead of this ask is not known yet: the noted hand stays empty, the ask is
        // refused and the bill stays in hand.
        coop::hand_item::ApplyOwedNow(session, senderSlot);
        if (!coop::hand_item::HandStateOwed(senderSlot))
            a.hand = HandAt{coop::hand_item::HeldItem(senderSlot), coop::hand_item::HeldClass(senderSlot),
                            coop::hand_item::HoldGeneration(senderSlot)};
    }
    sl.queue.Push(std::move(a), kMaxQueued);   // room was checked above
}

void OnAnswer(const N::AtmAnswerPayload& p) {
    N::Session* const s = Client();
    for (auto it = g_pending.begin(); it != g_pending.end(); ++it) {
        if (it->nonce != p.nonce) continue;
        const coop::hand_carry::Pledge pledge = it->pledge;
        g_pending.erase(it);
        if (!p.granted) {
            ++g_counts.depositsRefused;
            UE_LOGI("atm_intent: CLIENT the host refused the bill -- it stays in hand");
            return;
        }
        // Agreed: hand_carry destroys the pledged bill if the hand still holds it, and the host hears which.
        const bool spent = coop::hand_carry::OnConsumed(pledge);
        if (spent) ++g_counts.billsSpent;
        else ++g_counts.keptBills;
        if (s) SendWord(*s, p.nonce, spent);
        UE_LOGI("atm_intent: CLIENT the host agreed to the bill -- destroyed here %d", spent ? 1 : 0);
        return;
    }
    // Every grant is met by a word, or the host would wait on this peer's grant for ever.
    if (p.granted) {
        ++g_counts.strayGrants;
        if (s) SendWord(*s, p.nonce, false);
    } else {
        ++g_counts.strayRefusals;
    }
    UE_LOGW("atm_intent: CLIENT an ATM answer #%u (granted %d) matches no bill asked", p.nonce, p.granted ? 1 : 0);
}

void OnDisconnect() {
    if (g_counts.withdrawsAsked || g_counts.depositsAsked || g_counts.withdrawsRun || g_counts.depositsPaid || g_counts.refused)
        UE_LOGI("atm_intent: session end -- withdrawals asked %u run %u (%d points), deposits asked %u agreed %u paid %u, "
                "bills spent %u kept %u, refused %u",
                g_counts.withdrawsAsked, g_counts.withdrawsRun, g_counts.withdrawnPoints, g_counts.depositsAsked, g_counts.granted,
                g_counts.depositsPaid, g_counts.billsSpent, g_counts.keptBills, g_counts.refused);
    g_counts = Counts{};
    g_pending.clear();
    g_owedWords.clear();
    g_nextNonce = 0;
    g_tally.Clear();
    for (uint32_t& n : g_refused) n = 0;
}

Counts Read() {
    Counts c = g_counts;
    c.refusedBusy = g_refused[static_cast<size_t>(Why::Busy)];
    c.refusedShort = g_refused[static_cast<size_t>(Why::Short)];
    c.refusedList = g_refused[static_cast<size_t>(Why::ListMismatch)];
    c.refusedUncounted = g_refused[static_cast<size_t>(Why::NotCounted)];
    return c;
}

}  // namespace coop::atm_intent
