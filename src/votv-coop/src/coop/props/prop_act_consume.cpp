// coop/props/prop_act_consume.cpp -- the Consume family (family 25 of prop_act's registry): a client's own use of a shared prop that
// feeds or hands something to that player and spends a count the host keeps. Two-phase: reserved, granted, replayed on the
// asker's copy, committed, and written at the commit (Apply::AtCommit).
//
// 0.9.0n, at actionOptionIndex: a vaccine's action 4 is its shot and leaves it `used`; a pizza whose lid is `opened` (its
// animation done) feeds and takes a `health` (slice) at action 4; a pumpkin pie hands a slice and a shrimp bowl drops a shrimp
// (`piecesLeft`, `shrimps`); a gamer yogurt's first opens it (`open`, a rolled `cap`), each later one feeds and spends a `uses`; a disc box's action 7 takes its last USB
// stick into the hand. At playerUsedOn: a held USB stick goes into a disc box (`discs`, at most 20), a held gas can fills from a
// Firetank gas tank (min(its fuel, 1000, 100 - the can's amount)). A grill's action 7 takes its lid into the hand (`hasLid`), its
// playerUsedOn puts a held lid back, its addCoal adds one of its `coals` (at most 16); its state is the kitchen family's. A
// client's use is cancelled and asked: the host reserves the prop, the asker's copy replays the game's own use under prop_act's
// latch and commits whether the count moved; at the commit the host spends the count on its copy and the stock family tells it
// (coop/props/prop_act_stock; a vaccine's `used` is its state too). An abort, or a commit the host refuses, sends the asker's copy the
// host's state, which puts it back; the host's judge reads the host's own copy of the asker's hand for the amount a gas can holds.
// Ported from Ghezra/Multivoid's prop verb lane.

#include "prop_act_kit.h"  // co-located private header

#include "coop/props/prop_act_port_dev.h"   // the asks it counts

#include "ue_wrap/devices/kitchen.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/hand_spend.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_judge.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_state.h"
#include "coop/props/prop_act_stock.h"

#include "ue_wrap/actors/bucket.h"
#include "ue_wrap/actors/gas_can.h"
#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/facts/function_row.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>

namespace coop::prop_act_consume {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace sg = ue_wrap::script_gate;
namespace RQ = coop::prop_act_request;
namespace PF = coop::prop_act_families;
namespace PS = coop::prop_act_stock;
namespace K  = coop::prop_act_kit;
namespace CC = ue_wrap::component_calls;
using coop::prop_act_host::Tally;

UE_FACT_FN(kRowVaccine, "prop_act_consume", L"prop_vaccine_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowPizza, "prop_act_consume", L"prop_pizza_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowPie, "prop_act_consume", L"prop_pumpkinpie_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowShrimp, "prop_act_consume", L"prop_food_shrimp_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowYogurt, "prop_act_consume", L"prop_arirGamerYogur_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowDiscTake, "prop_act_consume", L"prop_discBox_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowDiscPut, "prop_act_consume", L"prop_discBox_C", L"playerUsedOn", Declared);
UE_FACT_FN(kRowTankFill, "prop_act_consume", L"prop_firetankGastank_C", L"playerUsedOn", Declared);
UE_FACT_FN(kRowLidTake, "prop_act_consume", L"prop_bbq_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowLidPut, "prop_act_consume", L"prop_bbq_C", L"playerUsedOn", Declared);
UE_FACT_FN(kRowCoal, "prop_act_consume", L"prop_bbq_C", L"addCoal", Declared);
UE_FACT_FN(kRowHoney, "prop_act_consume", L"prop_jar_honey_C", L"actionOptionIndex", Declared);
constexpr int kTagBase = 0x504D4E00;   // "PMN" + the watch's place

// The ops (verb[0]). A disc put carries the held stick's kind (byte 1, 0..2); the others carry nothing (a gas fill's amount is
// what the host reads off its copy of the asker's can).
enum Op : uint8_t { kOpVaccine = 1, kOpPizza, kOpPie, kOpShrimp, kOpYogurt, kOpDiscTake, kOpDiscPut, kOpFill, kOpLidTake, kOpLidPut,
                   kOpCoal, kOpHoney, kOpEnd };
constexpr const char* kOpName[] = {"", "vaccine shot", "pizza bite", "pumpkin pie slice", "shrimp", "gamer yogurt", "disc box take",
                                   "disc box put", "gas tank fill", "grill lid take", "grill lid put", "grill coal", "jar of honey"};
constexpr const wchar_t* kTargets[] = {L"prop_vaccine_C", L"prop_pizza_C", L"prop_pumpkinpie_C", L"prop_food_shrimp_C", L"prop_arirGamerYogur_C",
                                       L"prop_discBox_C", L"prop_firetankGastank_C", L"prop_bbq_C", L"prop_jar_honey_C", nullptr};
constexpr const wchar_t* kHoney = L"prop_jar_honey_C";
constexpr const wchar_t* kJarRow = L"cleanjar";   // what an eaten jar becomes
constexpr const wchar_t* kUsb = L"prop_usb_C";
constexpr const wchar_t* kUsbSuper = L"prop_usb_super_C";
constexpr const wchar_t* kGasCan = L"prop_gascan_C";
constexpr const wchar_t* kGrill = L"prop_bbq_C";
constexpr const wchar_t* kCoal = L"prop_coal_s_C";
constexpr const wchar_t* kLidRow = L"bbq_1";   // the lid prop's row, which the grill's put matches the held prop by
constexpr uint8_t kActUse = 4, kActDisc = 7;
constexpr int32_t kMaxDiscs = 20, kMaxCoals = 16;
constexpr float kCanMax = 100.f, kTakeMax = 1000.f;   // the refuel's own bounds: a can holds 100, a fill takes at most 1000
constexpr const char* kDead =
    "a client's own use of a vaccine, a pizza, pie, shrimp bowl, yogurt, disc box, gas tank or grill spends the count on its copy alone";

uint32_t EidOf(void* prop) {
    const EL::ElementId eid = EL::Registry::Get().EidForActor(prop);
    return eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}
bool Is(void* o, const wchar_t* cls) { return K::IsKind(o, cls); }
int32_t Count(void* o, const wchar_t* field) {
    const int32_t* const n = K::IntAt(o, field);
    return n ? *n : 0;
}
int32_t Discs(void* box) {
    int32_t kinds[kMaxDiscs] = {}, n = 0;
    return PS::ReadDiscs(box, kinds, n) ? n : -1;
}
// The held stick's kind as the box's own put adds it: a super stick 1, any other 0.
uint8_t StickKind(void* stick) { return Is(stick, kUsbSuper) ? 1 : 0; }

// ---- the client's half ----

// The op a client's call would run on this copy now, or 0 when the game's own body refuses it (it runs and shows its hint).
uint8_t OpOf(const sg::Call& c, void* held) {
    void* const o = c.object;
    if (c.tag == kTagBase + 5)   // a disc box's put of a held stick
        return Is(held, kUsb) && Discs(o) >= 0 && Discs(o) < kMaxDiscs ? kOpDiscPut : 0;
    if (c.tag == kTagBase + 6) {   // a gas tank's fill of a held can
        const float* const f = K::FloatAt(o, L"fuel");
        return Is(held, kGasCan) && f && *f > 0.f ? kOpFill : 0;
    }
    if (c.tag == kTagBase + 9)    // a grill's put of a held lid
        return K::PropNameIs(held, kLidRow) && !K::GetBool(o, L"hasLid") ? kOpLidPut : 0;
    if (c.tag == kTagBase + 10)   // a grill's coal, from a held coal's left use
        return Is(held, kCoal) && Count(o, L"coals") < kMaxCoals ? kOpCoal : 0;
    const uint8_t a = K::ActionOf(c);
    if (Is(o, kGrill)) return c.tag == kTagBase + 8 && a == kActDisc && K::GetBool(o, L"hasLid") ? kOpLidTake : 0;
    if (Is(o, L"prop_discBox_C")) return a == kActDisc && Discs(o) > 0 ? kOpDiscTake : 0;
    if (a != kActUse) return 0;
    if (Is(o, kHoney)) return kOpHoney;
    if (Is(o, L"prop_vaccine_C")) return !K::GetBool(o, L"used") ? kOpVaccine : 0;
    if (Is(o, L"prop_pizza_C")) return K::GetBool(o, L"opened") && Count(o, L"health") > 0 ? kOpPizza : 0;   // the flag the bite's body reads
    if (Is(o, L"prop_pumpkinpie_C")) return Count(o, L"piecesLeft") > 0 ? kOpPie : 0;
    if (Is(o, L"prop_food_shrimp_C")) return Count(o, L"shrimps") > 0 ? kOpShrimp : 0;
    if (Is(o, L"prop_arirGamerYogur_C")) return !K::GetBool(o, L"open") || Count(o, L"uses") > 0 ? kOpYogurt : 0;
    return 0;
}

// [dev] the ported families' drill's red (prop_act_port_ask_off): a client's use runs on its copy alone, unasked.
bool AskOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_port_ask_off);
    return s;
}

sg::Verdict PreUse(const sg::Call& c) {
    N::Session* const s = K::Linked();
    if (!s || !c.object) return sg::Verdict::Run;
    // The host's own use of a prop a client has reserved is cancelled; a ported family's run for a client is let through.
    if (s->role() == N::Role::Host) return K::InHostRun() ? sg::Verdict::Run : RQ::internal::HostPre(c.object);
    if (RQ::internal::ReplayingTarget(c.object)) return sg::Verdict::Run;     // the granted use, replayed
    EL::ElementId eid = EL::kInvalidId;
    if (!PF::SharedTarget(c.object, EL::ElementType::Prop, eid)) return sg::Verdict::Run;
    void* const local = coop::players::Registry::Get().Local();
    E::MainPlayerGrabState g{};
    void* const held = local && E::ReadMainPlayerGrabState(local, g) ? g.holdingActor : nullptr;
    const uint8_t op = OpOf(c, held);
    if (!op || AskOff()) return sg::Verdict::Run;
    RQ::Pending p;
    p.eid = static_cast<uint32_t>(eid);
    p.row = RQ::kFamily;
    p.target.Set(c.object);
    std::memset(p.verb, 0, sizeof(p.verb));
    p.verb[0] = static_cast<char>(op);
    if (op == kOpDiscPut) p.verb[1] = static_cast<char>(StickKind(held));
    if (op == kOpDiscPut || op == kOpFill || op == kOpLidPut || op == kOpCoal) coop::hand_item::AnnounceHeldNow(*s, local, held);   // the hold goes ahead of the ask
    const bool ok = RQ::Ask(p, N::PropActFamily::Consume);
    if (ok) K::dev::NoteAsked();
    UE_LOGI("prop_act_consume: CLIENT %s of eid %u asked of the host (ok=%d)", kOpName[op], static_cast<unsigned>(eid), ok ? 1 : 0);
    return sg::Verdict::Cancel;
}

// The count the replay should move, read before it, and what the commit word compares it with.
struct Before {
    int32_t count = 0;
    bool open = false;
    float fuel = 0.f;
    bool fed = false;   // the honey went down
};
Before g_before;

int32_t CountOf(void* o, uint8_t op) {
    switch (op) {
    case kOpPizza:    return Count(o, L"health");
    case kOpPie:      return Count(o, L"piecesLeft");
    case kOpShrimp:   return Count(o, L"shrimps");
    case kOpYogurt:   return Count(o, L"uses");
    case kOpDiscTake:
    case kOpDiscPut:  return Discs(o);
    case kOpLidTake:
    case kOpLidPut:   return K::GetBool(o, L"hasLid") ? 1 : 0;
    case kOpCoal:     return Count(o, L"coals");
    default:          return 0;
    }
}

// CLIENT: the granted use on this copy, as the player's own press ran it: its feed and its hand are this player's.
bool RunVerb(void* target, void* local, const PF::Verb& verb) {
    const uint8_t op = static_cast<uint8_t>(verb[0]);
    ue_wrap::FVector at{};
    E::TryGetActorLocation(target, at);
    g_before = Before{CountOf(target, op), K::GetBool(target, L"open"), K::FloatAt(target, L"fuel") ? *K::FloatAt(target, L"fuel") : 0.f};
    if (op == kOpHoney) {
        // The jar's own `eat` feeds its player and makes the empty jar; here it feeds alone, and the jar is the host's to change.
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(local), L"addFood"));
        if (!f.valid() || !f.Set<float>(L"food", 10.f) || !f.Set<float>(L"health", 100.f) || !ue_wrap::Call(local, f)) return false;
        g_before.fed = !f.Get<bool>(L"full");
        return true;
    }
    if (op == kOpCoal) {
        // The coal's own left use adds it and destroys the held coal: the add replayed, the coal let go as the game's use does.
        E::MainPlayerGrabState g{};
        if (!E::ReadMainPlayerGrabState(local, g) || !g.holdingActor) return false;
        CC::CallParamlessNamed(target, L"addCoal");
        if (Count(target, L"coals") > g_before.count) E::DestroyActor(g.holdingActor);
        return true;
    }
    if (op == kOpDiscPut || op == kOpFill || op == kOpLidPut) {
        E::MainPlayerGrabState g{};
        static R::InstanceOffset s_holdName(L"holding_name");
        const int32_t off = s_holdName.Of(local);
        if (!E::ReadMainPlayerGrabState(local, g) || !g.holdingActor || off < 0) return false;
        R::FName holdName;
        std::memcpy(&holdName, static_cast<const char*>(local) + off, sizeof(holdName));
        return ue_wrap::prop_use::CallPlayerUsedOn(target, local, nullptr, at, nullptr, g.holdingActor, holdName);
    }
    const uint8_t action = op == kOpDiscTake || op == kOpLidTake ? kActDisc : kActUse;
    return ue_wrap::prop_use::CallActionOptionIndex(target, local, nullptr, at, action, nullptr);
}

// 1 when the replay moved the count (or opened the yogurt, or drew the tank), 0 when the copy's own use refused.
uint8_t CommitWord(void* target, const PF::Verb& verb) {
    const uint8_t op = static_cast<uint8_t>(verb[0]);
    if (op == kOpHoney) return g_before.fed ? 1 : 0;   // 0: the player was full, and the jar stays
    if (op == kOpFill) {
        const float* const f = K::FloatAt(target, L"fuel");
        return f && *f < g_before.fuel ? 1 : 0;
    }
    if (op == kOpYogurt && !g_before.open) return K::GetBool(target, L"open") ? 1 : 0;
    if (op == kOpVaccine) return K::GetBool(target, L"used") ? 1 : 0;
    const int32_t now = CountOf(target, op);
    const bool adds = op == kOpDiscPut || op == kOpLidPut || op == kOpCoal;
    return (adds ? now > g_before.count : now < g_before.count) ? 1 : 0;
}

// ---- the host's half ----

struct Judged {
    bool valid = false;
    uint8_t op = 0;
    uint8_t stick = 0;
    float take = 0.f;
    std::wstring cls;   // the held item's class, which the commit spends
};
Judged g_judged[N::kMaxPeers];

bool InRoster(uint8_t slot) { return slot >= 1 && slot < N::kMaxPeers; }

std::optional<Tally> Judge(N::Session& session, uint8_t slot, const N::PropActRequestPayload& req, void* target) {
    if (!InRoster(slot)) return Tally::FitFamilyArg;
    g_judged[slot] = Judged{};
    const uint8_t op = static_cast<uint8_t>(req.verb[0]);
    if (op < kOpVaccine || op >= kOpEnd) return Tally::FitFamilyArg;
    const size_t argEnd = op == kOpDiscPut ? 2 : 1;
    if (!K::ZeroFrom(req.verb, argEnd)) return Tally::FitFamilyArg;
    const wchar_t* const want = op == kOpVaccine ? L"prop_vaccine_C" : op == kOpPizza ? L"prop_pizza_C" : op == kOpPie ? L"prop_pumpkinpie_C"
                              : op == kOpShrimp ? L"prop_food_shrimp_C" : op == kOpYogurt ? L"prop_arirGamerYogur_C"
                              : op == kOpFill ? L"prop_firetankGastank_C" : op == kOpHoney ? kHoney : op >= kOpLidTake ? kGrill : L"prop_discBox_C";
    if (!Is(target, want)) return Tally::FitFamilyArg;
    Judged j{true, op};
    switch (op) {
    case kOpVaccine:  if (K::GetBool(target, L"used")) return Tally::FitFamilyRule; break;
    case kOpPizza:    if (!K::GetBool(target, L"opened") || Count(target, L"health") <= 0) return Tally::FitFamilyRule; break;
    case kOpPie:      if (Count(target, L"piecesLeft") <= 0) return Tally::FitFamilyRule; break;
    case kOpShrimp:   if (Count(target, L"shrimps") <= 0) return Tally::FitFamilyRule; break;
    case kOpYogurt:   if (K::GetBool(target, L"open") && Count(target, L"uses") <= 0) return Tally::FitFamilyRule; break;
    case kOpDiscTake: if (Discs(target) <= 0) return Tally::FitFamilyRule; break;
    case kOpDiscPut: {
        if (static_cast<uint8_t>(req.verb[1]) > 1) return Tally::FitFamilyArg;
        if (Discs(target) < 0 || Discs(target) >= kMaxDiscs) return Tally::FitFamilyRule;
        coop::hand_item::ApplyOwedNow(session, slot);
        if (!coop::hand_item::HeldClassIsA(slot, kUsb)) return Tally::FitFamilyHand;
        // The kind is the host's read of the hand: a super stick 1, any other 0.
        j.stick = coop::hand_item::HeldClassIsA(slot, kUsbSuper) ? 1 : 0;
        j.cls = coop::hand_item::HeldClass(slot);
        break;
    }
    case kOpFill: {
        const float* const fuel = K::FloatAt(target, L"fuel");
        coop::hand_item::ApplyOwedNow(session, slot);
        if (!coop::hand_item::HeldClassIsA(slot, kGasCan)) return Tally::FitFamilyHand;
        // The can's amount is the host's read of its copy of the asker's can, never a number the client says.
        float amount = 0.f;
        if (!ue_wrap::gas_can::ReadAmount(coop::hand_item::MirrorActorForSlot(slot), amount)) return Tally::FitFamilyHand;
        if (!(amount >= 0.f && amount <= kCanMax)) return Tally::FitFamilyRule;
        j.take = fuel ? std::min({*fuel, kTakeMax, kCanMax - amount}) : 0.f;
        if (!(j.take > 0.f)) return Tally::FitFamilyRule;   // an empty tank, or a full can
        break;
    }
    case kOpHoney:   break;
    case kOpLidTake: if (!K::GetBool(target, L"hasLid")) return Tally::FitFamilyRule; break;
    case kOpLidPut:
    case kOpCoal: {
        if (op == kOpLidPut ? K::GetBool(target, L"hasLid") : Count(target, L"coals") >= kMaxCoals) return Tally::FitFamilyRule;
        coop::hand_item::ApplyOwedNow(session, slot);
        // The lid is a plain prop of the lid's row: the hold's row names it. A coal is its class.
        if (op == kOpLidPut ? coop::hand_item::HeldItem(slot) != kLidRow : !coop::hand_item::HeldClassIsA(slot, kCoal))
            return Tally::FitFamilyHand;
        j.cls = coop::hand_item::HeldClass(slot);
        break;
    }
    default: return Tally::FitFamilyArg;
    }
    if (!coop::prop_act_judge::TakeBudget(static_cast<uint8_t>(N::PropActFamily::Consume), slot)) return Tally::FitFamilyBudget;
    g_judged[slot] = j;
    return std::nullopt;
}

// A count spent by one on the host's copy, its own `upd` run; at none a pie or a shrimp bowl ends, as the game's take ends it.
void Spend(void* o, const wchar_t* field, const wchar_t* upd, bool endsAtNone) {
    int32_t* const n = K::IntAt(o, field);
    if (!n) return;
    *n = *n > 0 ? *n - 1 : 0;
    if (upd) CC::CallParamlessNamed(o, upd);
    if (endsAtNone && *n <= 0) E::DestroyActor(o);
}

// A commit of 1: the asker's copy moved the count; the host spends it on its copy and the stock family tells it.
std::optional<Tally> Apply(uint8_t slot, void* target) {
    if (!InRoster(slot) || !g_judged[slot].valid) return Tally::FitFamilyArg;
    const Judged j = g_judged[slot];
    switch (j.op) {
    case kOpVaccine:
        K::SetBool(target, L"used", true);
        CC::CallParamlessNamed(target, L"Init");   // its own look, empty
        break;
    case kOpPizza:  Spend(target, L"health", L"updSlices", false); break;
    case kOpPie:    Spend(target, L"piecesLeft", L"upd", true); break;
    case kOpShrimp: Spend(target, L"shrimps", L"upd", true); break;
    case kOpYogurt:
        if (!K::GetBool(target, L"open")) {
            // Opened, its cap the host's own roll (the asker's copy takes it with the state).
            K::SetBool(target, L"open", true);
            K::SetBool(target, L"cap", (std::rand() % 2) == 0);
            CC::CallParamlessNamed(target, L"set");
        } else {
            Spend(target, L"uses", L"set", false);
        }
        break;
    case kOpDiscTake:
    case kOpDiscPut: {
        int32_t kinds[kMaxDiscs + 1] = {}, n = 0;
        if (!PS::ReadDiscs(target, kinds, n)) return Tally::FitFamilyUnread;
        if (j.op == kOpDiscPut) {
            if (n >= kMaxDiscs) return Tally::FitFamilyRule;
            if (!coop::hand_spend::Spend(slot, j.cls.c_str(), 1)) return Tally::FitFamilyHand;
            kinds[n++] = j.stick;
        } else if (n > 0) {
            --n;
        }
        PS::WriteDiscs(target, kinds, n);
        break;
    }
    case kOpFill:
        if (float* const fuel = K::FloatAt(target, L"fuel")) *fuel = std::fmax(0.f, *fuel - j.take);
        break;
    case kOpHoney:
        if (!ue_wrap::bucket::ReplaceProp(target, kJarRow, target)) return Tally::FitFamilyUnread;
        E::DestroyActor(target);
        break;
    case kOpLidTake: ue_wrap::kitchen::ApplyLid(target, false); break;
    case kOpLidPut:
    case kOpCoal:
        // The room is read before the hold is spent: no refusal follows the spend.
        if (j.op == kOpLidPut ? K::GetBool(target, L"hasLid") : Count(target, L"coals") >= kMaxCoals) return Tally::FitFamilyRule;
        if (!coop::hand_spend::Spend(slot, j.cls.c_str(), 1)) return Tally::FitFamilyHand;
        if (j.op == kOpLidPut) ue_wrap::kitchen::ApplyLid(target, true);
        else ue_wrap::kitchen::ApplyMode(target, Count(target, L"coals") + 1);
        break;
    default: return Tally::FitFamilyArg;
    }
    UE_LOGI("prop_act_consume: slot %u's %s spent on the host's eid %u", static_cast<unsigned>(slot), kOpName[j.op], EidOf(target));
    if (R::IsLive(target)) coop::prop_act_state::Changed(target);
    return std::nullopt;
}

// An abort: the asker's copy did not move the count (its own use refused), or moved it and could not commit: the host's state is sent
// to the asker alone, which puts the copy back.
void Aborted(uint8_t slot, void* target) {
    if (InRoster(slot) && target) coop::prop_act_state::SendStateTo(slot, target);
}

void OnRelease(uint8_t slot) {
    if (InRoster(slot)) g_judged[slot] = Judged{};
}
void OnPeerGone(uint8_t slot) { OnRelease(slot); }
void OnDisconnect() {
    for (Judged& j : g_judged) j = Judged{};
    g_before = Before{};
}

// HOST: its own player's shot used a vaccine: the stock family's state (prop_act_stock, its `used` flag) tells it.
void PostVaccine(const sg::Call& c) {
    if (K::IsHost() && c.object) coop::prop_act_state::Changed(c.object);
}

// ---- the registry's entry ----

const PF::WatchDef kWatches[] = {
    {kRowVaccine, kTagBase + 7, &PreUse, "vaccine shot", kDead, &PostVaccine},
    {kRowPizza, kTagBase + 0, &PreUse, "pizza bite", kDead},
    {kRowPie, kTagBase + 1, &PreUse, "pumpkin pie slice", kDead},
    {kRowShrimp, kTagBase + 2, &PreUse, "shrimp", kDead},
    {kRowYogurt, kTagBase + 3, &PreUse, "gamer yogurt", kDead},
    {kRowDiscTake, kTagBase + 4, &PreUse, "disc box take", kDead},
    {kRowDiscPut, kTagBase + 5, &PreUse, "disc box put", kDead},
    {kRowTankFill, kTagBase + 6, &PreUse, "gas tank fill", kDead},
    {kRowLidTake, kTagBase + 8, &PreUse, "grill lid take", kDead},
    {kRowLidPut, kTagBase + 9, &PreUse, "grill lid put", kDead},
    {kRowCoal, kTagBase + 10, &PreUse, "grill coal", kDead},
    {kRowHoney, kTagBase + 11, &PreUse, "jar of honey", kDead},
};

const PF::Family kFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::Consume),
    .name = "consume",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::AtCommit,
    .watches = kWatches,
    .watchCount = sizeof(kWatches) / sizeof(kWatches[0]),
    .runVerb = &RunVerb,
    .commitWord = &CommitWord,
    .judge = &Judge,
    .applyAtCommit = &Apply,
    .aborted = &Aborted,
    .onRelease = &OnRelease,
    .onPeerGone = &OnPeerGone,
    .onDisconnect = &OnDisconnect,
    .budget = {4.0f, 2.0f},
    .reachUU = 400.0f,   // a use at the use trace's length past the prop's bounds
    .targetClasses = kTargets,
};
const PF::Registrar kRegister(kFamily);

}  // namespace
}  // namespace coop::prop_act_consume
