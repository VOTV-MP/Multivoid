// coop/dev/atm_drill.cpp -- see coop/dev/atm_drill.h.

#include "coop/dev/atm_drill.h"

#include "atm_drill_acts.h"        // the ATM, the stand, the held item's use, the pickup (co-located private header)
#include "coffee_drill_detail.h"   // SpawnProp: a thing the host stands in its world

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"   // StartBackgroundWalk: the walk to the ATM
#include "coop/dev/drill_chat.h"
#include "coop/element/registry.h"
#include "coop/items/atm_intent.h"
#include "coop/items/money_counts.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/requester_feedback/requester_feedback.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/inventory.h"           // the pockets a put-away bill joins
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/devices/atm.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_player_verbs.h"  // simulateDrop: the game's put-away of the held item
#include "ue_wrap/world/economy.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace coop::dev::atm_drill {
namespace {

namespace A  = ue_wrap::atm;
namespace AA = coop::dev::atm_drill_acts;
namespace AI = coop::atm_intent;
namespace DC = coop::dev::drill_chat;
namespace E  = ue_wrap::engine;
namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace RF = coop::requester_feedback;
namespace RV = coop::rig_verdict;

constexpr const char* kVerdict = "atm";
constexpr const char* kHead = "[ATM-DRILL] ";
constexpr const char* kC = "[ATM-DRILL] C ";
constexpr const char* kH = "[ATM-DRILL] H ";
constexpr uint64_t kStepBoundMs = 180000;
constexpr int32_t kFund = 5000;          // the host's balance is raised by this before a withdrawal
constexpr int32_t kBillPrice = 100;      // the withdrawal counts two of the bill priced this
constexpr int kWalkDeadlineS = 120;
constexpr float kBillSideCm = 40.f;      // the host stands the deposit's bill this far beside the stand
constexpr int32_t kShortBalance = 150;   // the short arm's host balance, under the two bills' price
constexpr uint32_t kTwiceNonce = 0x7FFF0001u;   // the second ask's own number; the lane's start at 1

enum class Mode : uint8_t { Off, Withdraw, Deposit, Twice, Forge, Stow, Busy, Short };
Mode TheMode() {
    static const Mode m = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::atm_drill);
        if (v == "withdraw") return Mode::Withdraw;
        if (v == "deposit") return Mode::Deposit;
        if (v == "twice") return Mode::Twice;
        if (v == "forge") return Mode::Forge;
        if (v == "stow") return Mode::Stow;
        if (v == "busy") return Mode::Busy;
        if (v == "short") return Mode::Short;
        return Mode::Off;
    }();
    return m;
}

std::atomic<N::Session*> g_session{nullptr};
int g_step = 0;
uint64_t g_stepAt = 0;
ue_wrap::CachedObjRef g_atm;
ue_wrap::CachedObjRef g_bill;
std::shared_ptr<coop::director::BackgroundWalk> g_walk;
bool g_sawBusy = false;
RF::Counts g_heard{};          // HOST: what was sent to a requester by then
AI::Counts g_base{};           // this peer's ATM counts when the arm's act began
int32_t g_points = 0;          // the host's balance when the arm's act began
int g_bills = 0;               // the kBillPrice bills standing by the ATM then
int32_t g_records = 0;         // slot 1's pocket records before the put-away
std::wstring g_billName;       // the bill the deposit's arms take from the host's world
uint32_t g_billCount = 0;      // HOST: slot 1's count of that name, as last read before a payment

// The arms that put a bill on the ATM: the host stands it, slot 1 takes it by its own pickup.
bool TakesABill() { return TheMode() == Mode::Deposit || TheMode() == Mode::Twice || TheMode() == Mode::Stow; }

void Next(int step) {
    g_step = step;
    g_stepAt = N::NowMs();
}
bool Expired() { return N::NowMs() - g_stepAt > kStepBoundMs; }
void Ends(RV::Outcome o, const char* why) {
    if (o == RV::Outcome::Pass) UE_LOGI("%sPASS: %s", kHead, why);
    else UE_LOGW("%s%s: %s", kHead, o == RV::Outcome::Fail ? "FAIL" : "INVALID", why);
    RV::Say(kVerdict, o, "%s", why);
    g_step = 99;
    // A client's end is told to the host, whose wait on the arm ends with it.
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    if (s && s->role() == coop::net::Role::Client) DC::Say(std::string(kC) + "end");
}

// The host's wait on an arm the client ended.
bool ClientEnded() { return DC::SeenHas(std::string(kC) + "end"); }
void Say(const char* who, const std::string& what) { DC::Say(std::string(who) + what); }

// The screen's index of the bill priced kBillPrice, -1 when none reads; its list in `bills`.
int32_t PickBill(void* screen, std::vector<A::Bill>& bills) {
    if (!A::ReadScreenBills(screen, bills, N::kAtmMaxBills)) return -1;
    for (size_t i = 0; i < bills.size(); ++i) {
        int32_t cost = 0;
        if (A::BillCost(screen, static_cast<int32_t>(i), cost) && cost == kBillPrice) return static_cast<int32_t>(i);
    }
    return -1;
}

// ---- the client ----

// The screen's button with two of the bill priced kBillPrice counted: the game's own count, debit and withdraw.
bool PressWithdraw(void* atm) {
    void* const screen = A::Screen(atm);
    std::vector<A::Bill> bills;
    const int32_t pick = PickBill(screen, bills);
    if (pick < 0) return false;
    std::vector<int32_t> counts(bills.size(), 0);
    counts[static_cast<size_t>(pick)] = 2;
    if (!A::WriteScreenCounts(screen, counts, N::kAtmMaxBills)) return false;
    // The button withdraws through the screen's own `atm`, which the game sets as a player opens the screen at an ATM.
    const int32_t oa = R::FindPropertyOffset(R::ClassOf(screen), L"atm");
    if (oa >= 0) *reinterpret_cast<void**>(static_cast<uint8_t*>(screen) + oa) = atm;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(
        R::ClassOf(screen), L"BndEvt__ui_atm_Button_56_K2Node_ComponentBoundEvent_0_OnButtonClickedEvent__DelegateSignature"));
    return f.valid() && ue_wrap::Call(screen, f);
}

// A withdrawal ask whose bill list is not the screen's: its names hash is off by one.
bool SendForged(N::Session& s, void* atm) {
    std::vector<A::Bill> bills;
    if (!A::ReadScreenBills(A::Screen(atm), bills, N::kAtmMaxBills) || bills.empty()) return false;
    N::AtmAskPayload p{};
    ue_wrap::FVector at{};
    E::TryGetActorLocation(atm, at);
    p.atX = at.X;
    p.atY = at.Y;
    p.atZ = at.Z;
    p.op = static_cast<uint8_t>(N::AtmOp::Withdraw);
    p.billCount = static_cast<uint8_t>(bills.size());
    p.namesHash = 0x1u;
    p.counts[0] = 1;
    return s.SendReliableToSlot(0, N::ReliableKind::AtmAsk, &p, sizeof(p));
}

// The deposit asked a second time, before the host can hear the hand empty.
bool SendAgain(N::Session& s, void* atm) {
    N::AtmAskPayload p{};
    ue_wrap::FVector at{};
    E::TryGetActorLocation(atm, at);
    p.atX = at.X;
    p.atY = at.Y;
    p.atZ = at.Z;
    p.op = static_cast<uint8_t>(N::AtmOp::Deposit);
    p.nonce = kTwiceNonce;
    return s.SendReliableToSlot(0, N::ReliableKind::AtmAsk, &p, sizeof(p));
}

// The first bill name of the screen's list.
bool FirstBill(void* atm, std::wstring& name) {
    std::vector<A::Bill> bills;
    if (!A::ReadScreenBills(A::Screen(atm), bills, N::kAtmMaxBills) || bills.empty()) return false;
    name = R::ToString(bills[0].name);
    return true;
}

bool UseHeldBill(void* atm, void* me) {
    void* used = nullptr;
    const bool ran = AA::UseHeld(atm, me, &used);
    if (used) g_bill.Set(used);
    return ran;
}

void ClientTick(N::Session& s, void* me) {
    std::string rest;
    switch (g_step) {
    case 0: {   // the walk to the ATM
        if (!coop::net_pump::IsWorldSettled()) return;
        ue_wrap::FVector mine{};
        E::TryGetActorLocation(me, mine);
        void* const atm = AA::NearestAtm(mine);
        if (!atm) return Ends(RV::Outcome::Invalid, "no ATM in this world");
        g_atm.Set(atm);
        const ue_wrap::FVector stand = AA::StandOf(atm);
        g_walk = coop::director::StartBackgroundWalk(stand, 80.f, kWalkDeadlineS);
        if (!g_walk) return Ends(RV::Outcome::Invalid, "the walk to the ATM did not start");
        UE_LOGI("%sclient: walking from (%.0f,%.0f,%.0f) to the stand (%.0f,%.0f,%.0f) of the ATM %ls", kHead, mine.X,
                mine.Y, mine.Z, stand.X, stand.Y, stand.Z, R::ToString(R::NameOf(atm)).c_str());
        return Next(1);
    }
    case 1:
        if (!g_walk || g_walk->state.load() == 0) return;
        if (g_walk->state.load() != 1) return Ends(RV::Outcome::Invalid, "the walk to the ATM did not arrive");
        Say(kC, "at");
        return Next(2);
    case 2: {   // the act, once the host is ready for it
        void* const atm = g_atm.Get();
        if (!atm) return Ends(RV::Outcome::Invalid, "the ATM's copy is gone");
        if (!DC::SeenHas(std::string(kH) + "ready")) {
            if (Expired()) Ends(RV::Outcome::Invalid, "the host never said it was ready");
            return;
        }
        g_base = AI::Read();
        if (TheMode() == Mode::Withdraw) {
            if (!PressWithdraw(atm)) return Ends(RV::Outcome::Invalid, "the screen's withdrawal could not be pressed");
            Say(kC, "pressed");
            return Next(3);
        }
        if (TheMode() == Mode::Forge) {
            if (!SendForged(s, atm)) return Ends(RV::Outcome::Invalid, "the forged ask was not sent");
            Say(kC, "forged");
            return Next(9);
        }
        if (TheMode() == Mode::Busy || TheMode() == Mode::Short) {
            const uint32_t presses = TheMode() == Mode::Busy ? 2u : 1u;   // all in this one tick
            for (uint32_t i = 0; i < presses; ++i)
                if (!PressWithdraw(atm)) return Ends(RV::Outcome::Invalid, "the screen's withdrawal could not be pressed");
            if (AI::Read().withdrawsAsked - g_base.withdrawsAsked != presses)
                return Ends(RV::Outcome::Invalid, "not every press asked the host");
            Say(kC, "pressed");
            return Next(9);
        }
        // The bill the host stood in its world: the client's own pickup takes it, so the host counts it for slot 1.
        if (!DC::SeenRestOf(std::string(kH) + "bill ", &rest)) return Ends(RV::Outcome::Invalid, "the host named no bill");
        void* const bill = coop::element::LivePropActor(
            static_cast<coop::element::ElementId>(std::strtoul(rest.c_str(), nullptr, 10)));
        if (!bill) {
            if (Expired()) Ends(RV::Outcome::Invalid, "this copy has no mirror of the host's bill");
            return;
        }
        if (!FirstBill(atm, g_billName)) return Ends(RV::Outcome::Invalid, "the screen's bill list does not read");
        UE_LOGI("%sclient: the hand takes the host's bill '%ls'", kHead, g_billName.c_str());
        if (!AA::TakeByHand(me, bill)) return Ends(RV::Outcome::Invalid, "the bill could not be taken");
        return Next(10);
    }
    case 10:
        if (!AA::HandHolds(me, g_billName)) {
            if (Expired()) Ends(RV::Outcome::Invalid, "the bill never reached the hand");
            return;
        }
        return Next(4);
    case 3: {   // the withdrawal: asked of the host (this copy's withdraw cancelled), or run here, busy and idle again
        void* const atm = g_atm.Get();
        const bool busy = atm && A::IsBusy(atm);
        if (busy) g_sawBusy = true;
        const AI::Counts c = AI::Read();
        if (c.withdrawsAsked == g_base.withdrawsAsked && (!g_sawBusy || busy)) {
            if (Expired()) Ends(RV::Outcome::Invalid, "this copy's ATM neither asked nor ran the withdrawal");
            return;
        }
        Say(kC, "idle asked " + std::to_string(c.withdrawsAsked - g_base.withdrawsAsked) + " debits " +
                    std::to_string(c.debitsCancelled - g_base.debitsCancelled));
        return Next(9);
    }
    case 4: {   // the deposit: the held bill used on the ATM
        void* const atm = g_atm.Get();
        if (!coop::hand_item::LocalHandActor()) {
            if (Expired()) Ends(RV::Outcome::Invalid, "the bill never reached the hand");
            return;
        }
        if (TheMode() == Mode::Stow) {
            g_records = ue_wrap::inventory::LivePersonalStoreCount();
            if (g_records < 0) return Ends(RV::Outcome::Invalid, "the pockets do not read");
        }
        if (!atm || !UseHeldBill(atm, me)) return Ends(RV::Outcome::Invalid, "the bill's use on the ATM did not run");
        if (TheMode() == Mode::Twice && !SendAgain(s, atm)) return Ends(RV::Outcome::Invalid, "the second ask was not sent");
        // The put-away goes in the tick of the use, before any answer can arrive.
        if (TheMode() == Mode::Stow) {
            if (AI::Read().depositsAsked == g_base.depositsAsked)
                return Ends(RV::Outcome::Invalid, "the bill's use asked nothing of the host");
            if (!E::InvokeMainPlayerSimulateDrop(me, false, false, false) || coop::hand_item::LocalHandActor())
                return Ends(RV::Outcome::Invalid, "the game's put-away did not empty the hand");
        }
        Say(kC, "used");
        return Next(5);
    }
    case 5: {   // the bill's end: destroyed or kept on the host's agreement, or gone by this copy's own verb
        const AI::Counts c = AI::Read();
        const uint32_t asked = c.depositsAsked - g_base.depositsAsked;
        const bool answered = c.billsSpent != g_base.billsSpent || c.keptBills != g_base.keptBills ||
                              c.depositsRefused != g_base.depositsRefused;
        if (TheMode() == Mode::Twice) {
            if (c.strayGrants != g_base.strayGrants) Say(kC, "second granted");
            else if (c.strayRefusals != g_base.strayRefusals) Say(kC, "second refused");
            else if (asked == 0 && !g_bill.Alive()) Say(kC, "done asked 0");   // no lane took it: no answer will come
            else {
                if (Expired()) Ends(RV::Outcome::Invalid, "the second ask was never answered");
                return;
            }
            return Next(9);
        }
        if (TheMode() == Mode::Stow) {
            // The answer and the pocket record the put-away makes, in either order. A bill destroyed or refused is the
            // host's to judge by its own counts.
            const bool kept = c.keptBills != g_base.keptBills;
            if (!answered || (kept && ue_wrap::inventory::LivePersonalStoreCount() <= g_records)) {
                if (Expired()) Ends(RV::Outcome::Invalid, "the put-away bill was not answered, or never joined the pockets");
                return;
            }
            if (kept) Say(kC, "stowed");
            return Next(9);
        }
        if (!answered && g_bill.Alive()) {
            if (Expired()) Ends(RV::Outcome::Invalid, "the bill was neither spent nor answered");
            return;
        }
        Say(kC, "done asked " + std::to_string(asked));
        return Next(9);
    }
    default: return;
    }
}

// ---- the host ----

struct BillCount {
    ue_wrap::FVector at;
    std::wstring name;
    int n;
};
// The bills priced kBillPrice standing within 6 m of `atm`.
int BillsBy(void* atm) {
    std::vector<A::Bill> bills;
    const int32_t pick = PickBill(A::Screen(atm), bills);
    void* const cls = ue_wrap::object_index::ClassByName(L"prop_C");
    BillCount b{{}, {}, 0};
    if (pick < 0 || !cls || !E::TryGetActorLocation(atm, b.at)) return -1;
    b.name = R::ToString(bills[static_cast<size_t>(pick)].name);
    ue_wrap::object_index::ForEachInstanceOfKind(cls, [](void* ctx, void* obj, int32_t) {
        auto* const q = static_cast<BillCount*>(ctx);
        static R::InstanceOffset sName{L"Name"};
        ue_wrap::FVector at{};
        const int32_t on = obj && R::IsLive(obj) ? sName.Of(obj) : -1;
        if (on < 0 || !E::TryGetActorLocation(obj, at)) return;
        const float dx = at.X - q->at.X, dy = at.Y - q->at.Y, dz = at.Z - q->at.Z;
        if (dx * dx + dy * dy + dz * dz > 600.f * 600.f) return;
        const auto* const own = reinterpret_cast<const R::FName*>(static_cast<const uint8_t*>(obj) + on);
        if (_wcsicmp(R::ToString(*own).c_str(), q->name.c_str()) == 0) ++q->n;
    }, &b);
    return b.n;
}

// The arm's verdict, said at the event that decides it; the step bound says INVALID only.
void HostJudge() {
    const AI::Counts c = AI::Read();
    const uint32_t run = c.withdrawsRun - g_base.withdrawsRun, paid = c.depositsPaid - g_base.depositsPaid,
                   refused = c.refused - g_base.refused;
    const int32_t taken = c.withdrawnPoints - g_base.withdrawnPoints, gained = c.depositedPoints - g_base.depositedPoints;
    int32_t now = 0;
    ue_wrap::economy::ReadPoints(&now);
    std::string rest;
    char why[300];
    // The payment and the count's spend are one call on the host: the count read before it and after it are its two sides.
    const uint32_t counted = g_billName.empty() ? 0u : coop::money_counts::dev::Count(1, g_billName);
    if (!paid) g_billCount = counted;
    const bool fell = g_billCount == counted + 1;
    const auto waits = [](const char* never) {
        if (Expired()) Ends(RV::Outcome::Invalid, never);
    };
    const auto judge = [&why](bool pass) { Ends(pass ? RV::Outcome::Pass : RV::Outcome::Fail, why); };
    switch (TheMode()) {
    case Mode::Forge: {
        const uint32_t list = c.refusedList - g_base.refusedList;
        std::snprintf(why, sizeof(why), "a withdrawal whose bill list is not the host's: run %u, refused %u (for the list %u)",
                      run, refused, list);
        if (run) return judge(false);
        if (!refused) return waits("the forged ask was neither run nor refused");
        const uint64_t sounds = RF::CountsNow().soundsSent - g_heard.soundsSent;
        const size_t n = std::strlen(why);
        std::snprintf(why + n, sizeof(why) - n, ", refusal sounds sent %llu", static_cast<unsigned long long>(sounds));
        return judge(list == 1 && refused == 1 && sounds == 1);
    }
    case Mode::Withdraw: {
        if (refused) return Ends(RV::Outcome::Fail, "the host refused slot 1's withdrawal");
        if (!DC::SeenRestOf(std::string(kC) + "idle asked ", &rest)) return waits("slot 1 never finished its act");
        int asked = -1, debits = -1;
        if (::sscanf_s(rest.c_str(), "%d debits %d", &asked, &debits) != 2)
            return Ends(RV::Outcome::Invalid, "slot 1's word on its act does not read");
        // An asked withdrawal runs on the host when its ask arrives: the arm is judged once it ran.
        if (!run && asked != 0) return waits("slot 1 asked a withdrawal and the host never ran it");
        std::snprintf(why, sizeof(why), "withdrawals run %u (%d points), balance %d from %d, slot 1 asked %d, debits cancelled %d",
                      run, taken, now, g_points, asked, debits);
        if (!run || taken != 2 * kBillPrice || now != g_points - taken || debits != 1) return judge(false);
        UE_LOGI("%shost: %s", kHead, why);
        return Next(2);
    }
    case Mode::Busy: {
        const uint32_t busy = c.refusedBusy - g_base.refusedBusy;
        std::snprintf(why, sizeof(why), "two withdrawals in one tick: run %u (%d points), refused %u (busy %u), balance %d from %d",
                      run, taken, refused, busy, now, g_points);
        if (run >= 2 || refused != busy) return judge(false);
        if (run == 1 && busy == 1) return judge(taken == 2 * kBillPrice && now == g_points - taken);
        return waits("the host never judged both withdrawals");
    }
    case Mode::Short: {
        if (!run && !refused) return waits("the host neither ran nor refused the withdrawal");
        const uint32_t tooShort = c.refusedShort - g_base.refusedShort;
        const int bills = g_atm.Alive() ? BillsBy(g_atm.Get()) - g_bills : -1;
        std::snprintf(why, sizeof(why), "a withdrawal over the balance: run %u, refused %u (short %u), new bills %d, "
                      "balance %d from %d", run, refused, tooShort, bills, now, g_points);
        return judge(!run && tooShort == 1 && bills == 0 && now == g_points);
    }
    case Mode::Deposit: {
        const uint32_t kept = c.keptBills - g_base.keptBills;
        const bool unasked = DC::SeenRestOf(std::string(kC) + "done asked ", &rest) && rest == "0";
        if (!paid && !kept && !refused && !unasked) return waits("the host never paid, refused or heard of the bill");
        const uint32_t byAtm = c.paidByAtm - g_base.paidByAtm;
        std::snprintf(why, sizeof(why), "deposits paid %u (%u by the ATM, %d points), balance %d from %d, kept %u, refused %u, "
                      "asked nothing %d, bills counted %u from %u", paid, byAtm, gained, now, g_points, kept, refused,
                      unasked ? 1 : 0, counted, g_billCount);
        return judge(paid == 1 && byAtm == 1 && gained > 0 && now == g_points + gained && fell);
    }
    case Mode::Twice: {
        if (!DC::SeenRestOf(std::string(kC) + "second ", &rest)) {
            if (DC::SeenHas(std::string(kC) + "done asked 0"))
                return Ends(RV::Outcome::Fail, "nothing was asked of the host: the bill never went through the lane");
            return waits("slot 1 never told the second ask's answer");
        }
        const uint32_t byAtm = c.paidByAtm - g_base.paidByAtm;
        std::snprintf(why, sizeof(why), "one held bill asked twice: the second ask was %s, paid %u (%u by the ATM, %d points), "
                      "balance %d from %d, bills counted %u from %u", rest.c_str(), paid, byAtm, gained, now, g_points, counted,
                      g_billCount);
        return judge(rest == "refused" && paid == 1 && byAtm == 1 && now == g_points + gained && fell);
    }
    case Mode::Stow: {
        const uint32_t agreed = c.granted - g_base.granted, kept = c.keptBills - g_base.keptBills;
        std::snprintf(why, sizeof(why), "the bill put away as it was asked: agreed %u, told kept %u, paid %u, refused %u, "
                      "balance %d from %d", agreed, kept, paid, refused, now, g_points);
        if (paid || refused) return judge(false);
        if (agreed == 1 && kept == 1 && DC::SeenHas(std::string(kC) + "stowed")) return judge(now == g_points);
        return waits("the host never heard the put-away bill was kept");
    }
    case Mode::Off: return;
    }
}

void HostTick() {
    char why[200];
    switch (g_step) {
    case 0:
        if (!DC::SeenHas(std::string(kC) + "at")) return;
        {
            coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
            void* const body = rp ? rp->GetActor() : nullptr;
            ue_wrap::FVector at{};
            if (!body || !E::TryGetActorLocation(body, at)) return;
            g_atm.Set(AA::NearestAtm(at));
            if (g_atm.Alive()) g_bills = BillsBy(g_atm.Get());
            UE_LOGI("%shost: slot 1 stands at (%.0f,%.0f,%.0f); bills by the ATM %d", kHead, at.X, at.Y, at.Z, g_bills);
        }
        if (TheMode() == Mode::Withdraw || TheMode() == Mode::Forge || TheMode() == Mode::Busy) ue_wrap::economy::AddPoints(kFund);
        if (TheMode() == Mode::Short) {
            int32_t have = 0;
            if (ue_wrap::economy::ReadPoints(&have)) ue_wrap::economy::AddPoints(kShortBalance - have);
        }
        ue_wrap::economy::ReadPoints(&g_points);
        if (TheMode() == Mode::Short && g_points != kShortBalance)
            return Ends(RV::Outcome::Invalid, "the balance could not be put under the price");
        g_base = AI::Read();
        g_heard = RF::CountsNow();
        if (TakesABill()) {
            void* const atm = g_atm.Get();
            if (!atm || !FirstBill(atm, g_billName)) return Ends(RV::Outcome::Invalid, "the screen's bill list does not read");
            g_bill.Set(coop::dev::coffee_drill::detail::SpawnProp(L"prop_C", AA::SpotBy(atm, 0.f, kBillSideCm, 30.f),
                                                                 g_billName.c_str()));
            if (!g_bill.Get()) return Ends(RV::Outcome::Invalid, "the host's bill did not spawn");
            return Next(3);
        }
        Say(kH, "ready");
        return Next(1);
    case 1: return HostJudge();
    case 3: {   // the bill's element id, which the client's copy is found by
        void* const bill = g_bill.Get();
        if (!bill) return Ends(RV::Outcome::Invalid, "the host's bill is gone before it was taken");
        const auto eid = coop::element::Registry::Get().EidForActor(bill);
        if (eid == coop::element::kInvalidId) {
            if (Expired()) Ends(RV::Outcome::Invalid, "the host's bill never took an element id");
            return;
        }
        Say(kH, "bill " + std::to_string(static_cast<uint32_t>(eid)));
        Say(kH, "ready");
        return Next(1);
    }
    case 2: {   // the ATM idle again: both bills it made stand in the host's world
        void* const atm = g_atm.Get();
        if (!atm) return Ends(RV::Outcome::Invalid, "the ATM is gone");
        if (A::IsBusy(atm)) {
            if (Expired()) Ends(RV::Outcome::Invalid, "the ATM never finished");
            return;
        }
        // Its two lines are slot 1's: "Withdrawing..." of the press, and "ATM finished", made by the body that freed the ATM.
        const int bills = BillsBy(atm) - g_bills;
        const uint64_t lines = RF::CountsNow().hintsSent - g_heard.hintsSent;
        std::snprintf(why, sizeof(why), "two bills drawn by slot 1: %d stand by the ATM, the price taken once, "
                      "lines sent %llu of 2",
                      bills, static_cast<unsigned long long>(lines));
        return Ends(bills == 2 && lines == 2 ? RV::Outcome::Pass : RV::Outcome::Fail, why);
    }
    default: return;
    }
}

}  // namespace

void Install(N::Session* session) { g_session.store(session, std::memory_order_release); }

void Tick() {
    if (TheMode() == Mode::Off || g_step == 99) return;
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running()) return;
    if (g_stepAt == 0) g_stepAt = N::NowMs();
    auto& reg = coop::players::Registry::Get();
    void* const me = reg.Local();
    if (!me) return;
    if (s->role() == N::Role::Host) {
        if (ClientEnded()) return Ends(RV::Outcome::Invalid, "slot 1 ended the arm (its log says why)");
        return HostTick();
    }
    if (reg.LocalPeerId() == 1) ClientTick(*s, me);
}

void OnDisconnect() {
    g_session.store(nullptr, std::memory_order_release);
    g_step = 0;
    g_stepAt = 0;
    g_atm.Set(nullptr);
    g_bill.Set(nullptr);
    if (g_walk) coop::director::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
    g_sawBusy = false;
    g_base = AI::Counts{};
    g_points = 0;
    g_bills = 0;
    g_records = 0;
    g_billName.clear();
    g_billCount = 0;
}

}  // namespace coop::dev::atm_drill
