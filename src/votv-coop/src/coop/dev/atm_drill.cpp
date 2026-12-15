// coop/dev/atm_drill.cpp -- see coop/dev/atm_drill.h.

#include "coop/dev/atm_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"   // StartBackgroundWalk: the walk to the ATM
#include "coop/dev/drill_chat.h"
#include "coop/dev/drill_hand.h"
#include "coop/items/atm_intent.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/award_share.h"

#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/devices/atm.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/world/awards.h"
#include "ue_wrap/world/economy.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace coop::dev::atm_drill {
namespace {

namespace A  = ue_wrap::atm;
namespace AI = coop::atm_intent;
namespace AS = coop::award_share;
namespace AW = ue_wrap::awards;
namespace DC = coop::dev::drill_chat;
namespace E  = ue_wrap::engine;
namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;

constexpr const char* kVerdict = "atm";
constexpr const char* kHead = "[ATM-DRILL] ";
constexpr const char* kC = "[ATM-DRILL] C ";
constexpr const char* kH = "[ATM-DRILL] H ";
constexpr uint64_t kStepBoundMs = 180000;
constexpr int32_t kFund = 5000;          // the host's balance is raised by this before a withdrawal
constexpr int32_t kBillPrice = 100;      // the withdrawal counts two of the bill priced this
constexpr float kStandCm = 100.f;        // the stand is this far out from the bill slot
constexpr int kWalkDeadlineS = 120;

enum class Mode : uint8_t { Off, Withdraw, Deposit, Forge, Award };
Mode TheMode() {
    static const Mode m = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::atm_drill);
        return v == "withdraw" ? Mode::Withdraw : v == "deposit" ? Mode::Deposit : v == "forge" ? Mode::Forge
             : v == "award" ? Mode::Award : Mode::Off;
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
AI::Counts g_base{};           // this peer's ATM counts when the arm's act began
AS::Counts g_awardBase{};
int32_t g_points = 0;          // the host's balance when the arm's act began
AW::Kind g_kind = AW::Kind::Advancement;
AW::Entry g_pick;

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

// The ATM nearest `from`, from the object index.
struct Nearest {
    ue_wrap::FVector from;
    void* best;
    float d2;
};
void* NearestAtm(const ue_wrap::FVector& from) {
    void* const cls = ue_wrap::object_index::ClassByName(L"atm_C");
    if (!cls) return nullptr;
    Nearest n{from, nullptr, 1e12f};
    ue_wrap::object_index::ForEachInstanceOfKind(cls, [](void* ctx, void* obj, int32_t) {
        auto* const q = static_cast<Nearest*>(ctx);
        ue_wrap::FVector at{};
        if (!A::IsAtm(obj) || R::NameStartsWith(R::NameOf(obj), L"Default__") || !E::TryGetActorLocation(obj, at)) return;
        if (at.X == 0.f && at.Y == 0.f && at.Z == 0.f) return;   // an ATM with no place in the world (not the level's)
        const float d2 = (at.X - q->from.X) * (at.X - q->from.X) + (at.Y - q->from.Y) * (at.Y - q->from.Y);
        if (d2 < q->d2) {
            q->d2 = d2;
            q->best = obj;
        }
    }, &n);
    return n.best;
}

// Out from the ATM's bill slot (withdraw_loc), on the side away from the machine.
ue_wrap::FVector StandOf(void* atm) {
    ue_wrap::FVector at{}, slot{};
    E::TryGetActorLocation(atm, at);
    slot = at;
    const int32_t os = R::FindPropertyOffset(R::ClassOf(atm), L"withdraw_loc");
    void* const comp = os >= 0 ? *reinterpret_cast<void* const*>(static_cast<uint8_t*>(atm) + os) : nullptr;
    if (comp) E::TryGetComponentLocation(comp, slot);
    float fx = slot.X - at.X, fy = slot.Y - at.Y;
    const float fl = std::sqrt(fx * fx + fy * fy);
    if (fl < 1.f) {
        const ue_wrap::FVector f = E::GetActorForwardVector(atm);
        fx = f.X;
        fy = f.Y;
    } else {
        fx /= fl;
        fy /= fl;
    }
    return ue_wrap::FVector{slot.X + fx * kStandCm, slot.Y + fy * kStandCm, at.Z + 20.f};
}

// ---- the client ----

// The screen's button with two of the bill priced kBillPrice counted: the game's own count, debit and withdraw.
bool PressWithdraw(void* atm) {
    void* const screen = A::Screen(atm);
    std::vector<A::Bill> bills;
    if (!A::ReadScreenBills(screen, bills, N::kAtmMaxBills)) return false;
    int32_t pick = -1;
    for (size_t i = 0; i < bills.size() && pick < 0; ++i) {
        int32_t cost = 0;
        if (A::BillCost(screen, static_cast<int32_t>(i), cost) && cost == kBillPrice) pick = static_cast<int32_t>(i);
    }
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

// The first bill name of the screen's list, into the hand (the hold slot and the game's updateHold).
bool HoldBill(void* atm) {
    std::vector<A::Bill> bills;
    if (!A::ReadScreenBills(A::Screen(atm), bills, N::kAtmMaxBills) || bills.empty()) return false;
    const std::wstring name = R::ToString(bills[0].name);
    UE_LOGI("%sclient: the hand takes the bill '%ls'", kHead, name.c_str());
    return coop::dev::drill_hand::TakeIntoHandNow(name.c_str(), L"prop_C");
}

bool UseHeldBill(void* atm, void* me) {
    void* const hand = coop::hand_item::LocalHandActor();
    const int32_t off = R::FindPropertyOffset(R::ClassOf(me), L"holding_name");
    ue_wrap::FVector at{};
    if (!hand || off < 0 || !E::TryGetActorLocation(atm, at)) return false;
    R::FName held;
    std::memcpy(&held, static_cast<const char*>(me) + off, sizeof(held));
    g_bill.Set(hand);
    return ue_wrap::prop_use::CallPlayerUsedOn(atm, me, nullptr, at, nullptr, hand, held);
}

// lib_C's own progress call on `name` until this machine's copy completes it, at most 200 steps.
int Complete(void* me, AW::Kind kind, const std::wstring& name) {
    const bool adv = kind == AW::Kind::Advancement;
    void* const lib = R::FindClass(L"lib_C");
    void* const cdo = R::FindClassDefaultObject(L"lib_C");
    void* const fn = lib ? R::FindFunction(lib, adv ? L"progressAdvancement" : L"progressAchievement") : nullptr;
    int steps = 0;
    for (; steps < 200; ++steps) {
        int32_t award = 0;
        bool done = false;
        if (!AW::AwardOf(kind, name, award, done) || done) break;
        ue_wrap::ParamFrame f(fn);
        if (!cdo || !f.valid() || !f.Set<R::FName>(adv ? L"advancement" : L"achievement", ue_wrap::fname_utils::StringToFName(name)) ||
            !f.Set<void*>(L"__WorldContext", me) || !ue_wrap::Call(cdo, f))
            break;
    }
    return steps;
}

void ClientAward(void* me) {
    std::string rest;
    if (g_step == 0) {
        if (!DC::SeenRestOf(std::string(kH) + "award ", &rest) || rest.size() < 3) {
            if (Expired()) Ends(RV::Outcome::Invalid, "the host named no award");
            return;
        }
        const AW::Kind kind = rest[0] == 'v' ? AW::Kind::Advancement : AW::Kind::Achievement;
        const std::wstring name(rest.begin() + 2, rest.end());
        const bool reopened = AW::dev::Reopen(kind, name);
        const int steps = Complete(me, kind, name);
        const AS::Counts c = AS::Read();
        UE_LOGI("%sclient: '%ls' reopened here (%d), completed in %d step(s), claimed %u", kHead, name.c_str(), reopened ? 1 : 0, steps,
                c.claimed);
        Say(kC, "claimed " + std::to_string(c.claimed));
        Next(1);
    }
}

void ClientTick(N::Session& s, void* me) {
    if (TheMode() == Mode::Award) return ClientAward(me);
    std::string rest;
    switch (g_step) {
    case 0: {   // the walk to the ATM
        if (!coop::net_pump::IsWorldSettled()) return;
        ue_wrap::FVector mine{};
        E::TryGetActorLocation(me, mine);
        void* const atm = NearestAtm(mine);
        if (!atm) return Ends(RV::Outcome::Invalid, "no ATM in this world");
        g_atm.Set(atm);
        const ue_wrap::FVector stand = StandOf(atm);
        g_walk = coop::director::StartBackgroundWalk(stand, 80.f, kWalkDeadlineS);
        if (!g_walk) return Ends(RV::Outcome::Invalid, "the walk to the ATM did not start");
        UE_LOGI("%sclient: walking from (%.0f,%.0f,%.0f) to the stand (%.0f,%.0f,%.0f) of the ATM %ls", kHead, mine.X, mine.Y, mine.Z,
                stand.X, stand.Y, stand.Z, R::ToString(R::NameOf(atm)).c_str());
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
        if (!HoldBill(atm)) return Ends(RV::Outcome::Invalid, "the hand did not take a bill");
        return Next(4);
    }
    case 3: {   // the withdrawal: asked of the host (this copy's withdraw cancelled), or run here, busy and idle again
        void* const atm = g_atm.Get();
        const bool busy = atm && A::IsBusy(atm);
        if (busy) g_sawBusy = true;
        const AI::Counts c = AI::Read();
        if (c.withdrawsAsked == g_base.withdrawsAsked && (!g_sawBusy || busy)) {
            if (Expired()) Ends(RV::Outcome::Invalid, "this copy's ATM neither asked nor ran the withdrawal");
            return;
        }
        Say(kC, "idle asked " + std::to_string(c.withdrawsAsked - g_base.withdrawsAsked));
        return Next(9);
    }
    case 4: {   // the deposit: the held bill used on the ATM
        void* const atm = g_atm.Get();
        if (!coop::hand_item::LocalHandActor()) {
            if (Expired()) Ends(RV::Outcome::Invalid, "the bill never reached the hand");
            return;
        }
        if (!atm || !UseHeldBill(atm, me)) return Ends(RV::Outcome::Invalid, "the bill's use on the ATM did not run");
        Say(kC, "used");
        return Next(5);
    }
    case 5: {   // the bill spent: by the host's grant, or by this copy's own verb
        const AI::Counts c = AI::Read();
        const bool answered = c.billsSpent != g_base.billsSpent || c.depositsRefused != g_base.depositsRefused;
        if (!answered && g_bill.Alive()) {
            if (Expired()) Ends(RV::Outcome::Invalid, "the bill was neither spent nor answered");
            return;
        }
        Say(kC, "done asked " + std::to_string(c.depositsAsked - g_base.depositsAsked));
        return Next(9);
    }
    default: return;
    }
}

// ---- the host ----

bool PickPaying(AW::Kind kind, AW::Entry& pick) {
    std::vector<AW::Entry> all;
    if (!AW::Entries(kind, all)) return false;
    bool found = false;
    for (const auto& e : all) {
        if (e.award <= 0 || e.target <= 0 || e.target > 200) continue;
        if (!found || e.target < pick.target) {
            pick = e;
            found = true;
        }
    }
    return found;
}

void HostAward(void* me) {
    std::string rest;
    char why[240];
    switch (g_step) {
    case 0: {
        if (!g_session.load()->IsSlotWorldReady(1)) return;
        g_kind = AW::Kind::Advancement;
        if (!PickPaying(g_kind, g_pick)) {
            g_kind = AW::Kind::Achievement;
            if (!PickPaying(g_kind, g_pick)) return Ends(RV::Outcome::Invalid, "no entry pays an award");
        }
        AW::dev::Reopen(g_kind, g_pick.name);
        ue_wrap::economy::ReadPoints(&g_points);
        g_awardBase = AS::Read();
        Say(kH, std::string("award ") + (g_kind == AW::Kind::Advancement ? "v " : "a ") +
                    std::string(g_pick.name.begin(), g_pick.name.end()));
        UE_LOGI("%shost: the award '%ls' (%d points) named, balance %d", kHead, g_pick.name.c_str(), g_pick.award, g_points);
        return Next(1);
    }
    case 1:   // slot 1's claim
        if (!DC::SeenRestOf(std::string(kC) + "claimed ", &rest)) {
            if (Expired()) Ends(RV::Outcome::Invalid, "slot 1 never completed the award");
            return;
        }
        if (rest == "0") return Ends(RV::Outcome::Fail, "slot 1's pay was not claimed of the host");
        if (AS::Read().paid == g_awardBase.paid) {
            if (Expired()) Ends(RV::Outcome::Invalid, "slot 1's claim never reached the host");
            return;
        }
        UE_LOGI("%shost: slot 1's claim paid; the host completes the same entry in %d step(s)", kHead, Complete(me, g_kind, g_pick.name));
        {
            int32_t now = 0;
            ue_wrap::economy::ReadPoints(&now);
            const AS::Counts c = AS::Read();
            std::snprintf(why, sizeof(why), "paid %u, duplicates refused %u, balance %d from %d (the award %d)",
                          c.paid - g_awardBase.paid, c.duplicates - g_awardBase.duplicates, now, g_points, g_pick.award);
            const bool pass = c.paid - g_awardBase.paid == 1 && c.duplicates > g_awardBase.duplicates && now == g_points + g_pick.award;
            return Ends(pass ? RV::Outcome::Pass : RV::Outcome::Fail, why);
        }
    default: return;
    }
}

void HostTick(void* me) {
    if (TheMode() == Mode::Award) return HostAward(me);
    std::string rest;
    char why[200];
    switch (g_step) {
    case 0:
        if (!DC::SeenHas(std::string(kC) + "at")) return;
        if (TheMode() != Mode::Deposit) ue_wrap::economy::AddPoints(kFund);
        ue_wrap::economy::ReadPoints(&g_points);
        g_base = AI::Read();
        Say(kH, "ready");
        return Next(1);
    case 1: {
        const AI::Counts c = AI::Read();
        if (TheMode() == Mode::Forge) {
            if (c.withdrawsRun != g_base.withdrawsRun) return Ends(RV::Outcome::Fail, "the host ran a withdrawal whose bill list is not its own");
            if (c.refused != g_base.refused) return Ends(RV::Outcome::Pass, "the host refused a withdrawal whose bill list is not its own");
            if (Expired()) Ends(RV::Outcome::Invalid, "the forged ask was neither run nor refused");
            return;
        }
        const char* const mark = TheMode() == Mode::Withdraw ? "idle asked " : "done asked ";
        if (!DC::SeenRestOf(std::string(kC) + mark, &rest)) {
            if (Expired()) Ends(RV::Outcome::Invalid, "slot 1 never finished its act");
            return;
        }
        int32_t now = 0;
        ue_wrap::economy::ReadPoints(&now);
        if (TheMode() == Mode::Withdraw) {
            // An asked withdrawal runs on the host when its ask arrives: the arm is judged once it ran.
            if (c.withdrawsRun == g_base.withdrawsRun && rest != "0") {
                if (Expired()) Ends(RV::Outcome::Invalid, "slot 1 asked a withdrawal and the host never ran it");
                return;
            }
            std::snprintf(why, sizeof(why), "withdrawals run %u (%d points), balance %d from %d, slot 1 asked %s",
                          c.withdrawsRun - g_base.withdrawsRun, c.withdrawnPoints - g_base.withdrawnPoints, now, g_points, rest.c_str());
            const bool pass = c.withdrawsRun > g_base.withdrawsRun && now == g_points - (c.withdrawnPoints - g_base.withdrawnPoints);
            return Ends(pass ? RV::Outcome::Pass : RV::Outcome::Fail, why);
        }
        std::snprintf(why, sizeof(why), "deposits paid %u (%d points), balance %d from %d, slot 1 asked %s",
                      c.depositsPaid - g_base.depositsPaid, c.depositedPoints - g_base.depositedPoints, now, g_points, rest.c_str());
        const bool pass = c.depositsPaid > g_base.depositsPaid && now == g_points + (c.depositedPoints - g_base.depositedPoints);
        return Ends(pass ? RV::Outcome::Pass : RV::Outcome::Fail, why);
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
        return HostTick(me);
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
    g_awardBase = AS::Counts{};
    g_points = 0;
}

}  // namespace coop::dev::atm_drill
