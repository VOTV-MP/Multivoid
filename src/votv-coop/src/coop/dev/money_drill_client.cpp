// coop/dev/money_drill_client.cpp -- slot 1's half of the money drill: a script of the player's own verbs, each step ended by the
// event that says it is done. See coop/dev/money_drill.h; the host judges in money_drill.cpp.

#include "money_drill_detail.h"

#include "atm_drill_acts.h"                   // the ATM, the held item's use, the pickup (co-located private header)
#include "container_intent_drill_throw.h"     // Aimer: the camera on a basket's opening
#include "container_route_drill_detail.h"     // UseWithRun: a held item put into a container
#include "drive_drill_verbs.h"                // Throw

#include "coop/dev/director/director.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/drill_hand.h"
#include "coop/dev/drill_packs.h"
#include "coop/element/registry.h"
#include "coop/items/atm_intent.h"
#include "coop/net/net_clock.h"
#include "coop/player/hand_item.h"
#include "coop/props/container_act_request.h"
#include "coop/props/prop_drop_intent.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_player_verbs.h"

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

namespace coop::dev::money_drill::detail {
namespace {

namespace AA  = coop::dev::atm_drill_acts;
namespace AI  = coop::atm_intent;
namespace CAR = coop::props::container_act_request;
namespace CID = coop::dev::container_intent_drill::detail;
namespace DC  = coop::dev::drill_chat;
namespace DP  = coop::dev::drill_packs;
namespace DV  = coop::dev::drive_drill_verbs;
namespace E   = ue_wrap::engine;
namespace HB  = coop::hand_item;
namespace PDI = coop::prop_drop_intent;
namespace R   = ue_wrap::reflection;
namespace RD  = coop::dev::container_route_drill::detail;
namespace RV  = coop::rig_verdict;

constexpr int kWalkDeadlineS = 120;
constexpr float kDroppedReachCm = 400.f;  // a dropped bill is looked for this near the player

enum class Op : uint8_t { Walk, Ask, Take, Go, Stage, Use, UseAndStow, Kept, PutAway, DropWorld, DropTakeBack, PutBox, Throw, Equip,
                          Ok, Save };
enum class Item : uint8_t { None, Small, Work, Big, Box, Basket };
struct Step {
    Op op;
    const char* leg;
    Item item;
};

// The legs in order, each starting from an empty hand; see coop/dev/money_drill.h for what each one is judged on.
constexpr Step kWays[] = {
    {Op::Walk, "", Item::None},
    {Op::Go, "a", Item::None}, {Op::Stage, "a", Item::Big}, {Op::Use, "a", Item::None}, {Op::Ok, "a", Item::None},
    {Op::Go, "d", Item::None}, {Op::DropWorld, "d", Item::None}, {Op::Ok, "d", Item::None},
    {Op::Ask, "b", Item::Small}, {Op::Take, "b", Item::Small}, {Op::PutAway, "b", Item::None}, {Op::Go, "b", Item::None},
    {Op::Stage, "b", Item::Big}, {Op::Use, "b", Item::None}, {Op::Ok, "b", Item::None}, {Op::PutAway, "b", Item::None},
    {Op::Ask, "h", Item::Work}, {Op::Take, "h", Item::Work}, {Op::Go, "h", Item::None}, {Op::DropTakeBack, "h", Item::Work},
    {Op::Use, "h", Item::None}, {Op::Ok, "h", Item::None},
    {Op::Ask, "i", Item::Work}, {Op::Take, "i", Item::Work}, {Op::Go, "i", Item::None}, {Op::UseAndStow, "i", Item::None},
    {Op::Kept, "i", Item::None}, {Op::Stage, "i", Item::Work}, {Op::Use, "i", Item::None}, {Op::Ok, "i", Item::None},
    {Op::Ask, "box", Item::Box}, {Op::Ask, "p", Item::Work}, {Op::Take, "p", Item::Work}, {Op::Go, "p", Item::None},
    {Op::PutBox, "p", Item::Box}, {Op::Ok, "p", Item::None},
    {Op::Go, "s", Item::None}, {Op::Stage, "s", Item::Big}, {Op::PutBox, "s", Item::Box}, {Op::Ok, "s", Item::None},
    {Op::PutAway, "s", Item::None},
    {Op::Ask, "basket", Item::Basket}, {Op::Ask, "t", Item::Work}, {Op::Take, "t", Item::Work}, {Op::Go, "t", Item::None},
    {Op::Throw, "t", Item::Basket}, {Op::Ok, "t", Item::None},
    {Op::Go, "j", Item::None}, {Op::Equip, "j", Item::Box}, {Op::Stage, "j", Item::Work}, {Op::Use, "j", Item::None},
    {Op::Ok, "j", Item::None},
};
constexpr Step kRestartFirst[] = {
    {Op::Walk, "", Item::None},
    {Op::Stage, "k", Item::Big}, {Op::PutAway, "k", Item::None},
    {Op::Ask, "r", Item::Small}, {Op::Take, "r", Item::Small}, {Op::PutAway, "r", Item::None},
    {Op::Save, "", Item::None},
};
constexpr Step kRestartSecond[] = {
    {Op::Walk, "", Item::None},
    {Op::Go, "g1", Item::None}, {Op::Stage, "g1", Item::Big}, {Op::Use, "g1", Item::None}, {Op::Ok, "g1", Item::None},
    {Op::PutAway, "g1", Item::None},
    {Op::Go, "g2", Item::None}, {Op::Stage, "g2", Item::Small}, {Op::Use, "g2", Item::None}, {Op::Ok, "g2", Item::None},
};

int g_life = 1;
size_t g_at = 0;
int g_phase = 0;  // 0 before the step's act, above it while its event is waited for
uint64_t g_stepAt = 0;
bool g_over = false;  // the host ended the run, or the script is through
std::shared_ptr<coop::director::BackgroundWalk> g_walk;
ue_wrap::CachedObjRef g_atm;
std::vector<std::wstring> g_names;  // the screen's bills, cheapest first
uint32_t g_billEid = 0, g_boxEid = 0, g_basketEid = 0;
uint32_t g_intents0 = 0, g_kept0 = 0;
CID::Aimer g_aimer;

void Fail(const std::string& why) { End(RV::Outcome::Invalid, why); }

std::wstring NameOf(Item item) {
    if (g_names.size() < 3) return {};
    return item == Item::Small ? g_names[0] : item == Item::Work ? g_names[1] : item == Item::Big ? g_names.back() : std::wstring();
}
std::string Narrow(const std::wstring& w) { return std::string(w.begin(), w.end()); }
std::string WhatOf(Item item) {
    return item == Item::Box ? "box" : item == Item::Basket ? "basket" : Narrow(NameOf(item));
}
bool Seen(const std::string& words) { return DC::SeenHas(std::string(kH) + words); }

void* Actor(uint32_t eid) { return coop::element::LivePropActor(static_cast<coop::element::ElementId>(eid)); }

void Next() {
    ++g_at;
    g_phase = 0;
    g_stepAt = coop::net::NowMs();
}

bool HandEmpty() { return !HB::LocalHandActor(); }

// The nearest prop_C of `name` to the player, the one its drop just made.
void* Dropped(void* me, const std::wstring& name) {
    struct Find {
        ue_wrap::FVector from;
        const std::wstring* name;
        void* best;
        float d2;
    } f{{}, &name, nullptr, kDroppedReachCm * kDroppedReachCm};
    void* const cls = ue_wrap::object_index::ClassByName(L"prop_C");
    if (!cls || !E::TryGetActorLocation(me, f.from)) return nullptr;
    ue_wrap::object_index::ForEachInstanceOfKind(cls, [](void* ctx, void* obj, int32_t) {
        auto* const q = static_cast<Find*>(ctx);
        ue_wrap::FVector at{};
        if (!R::IsLive(obj) || R::NameStartsWith(R::NameOf(obj), L"Default__") || !E::TryGetActorLocation(obj, at)) return;
        const float dx = at.X - q->from.X, dy = at.Y - q->from.Y, dz = at.Z - q->from.Z;
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 < q->d2 && _wcsicmp(ue_wrap::prop::GetPropNameString(obj).c_str(), q->name->c_str()) == 0) {
            q->best = obj;
            q->d2 = d2;
        }
    }, &f);
    return f.best;
}

// One tick of the current step: its act once, then its event. True when it is done.
bool Run(coop::net::Session&, void* me, const Step& st) {
    const std::string leg = st.leg;
    switch (st.op) {
    case Op::Walk: {
        if (g_phase == 0) {
            if (!coop::net_pump::IsWorldSettled()) return false;
            ue_wrap::FVector mine{};
            E::TryGetActorLocation(me, mine);
            void* const atm = AA::NearestAtm(mine);
            if (!atm) return Fail("no ATM in this world"), false;
            g_atm.Set(atm);
            g_walk = coop::director::StartBackgroundWalk(AA::StandOf(atm), 80.f, kWalkDeadlineS);
            if (!g_walk) return Fail("the walk to the ATM did not start"), false;
            g_phase = 1;
            return false;
        }
        if (g_phase == 1) {
            if (!g_walk || g_walk->state.load() == 0) return false;
            if (g_walk->state.load() != 1) return Fail("the walk to the ATM did not arrive"), false;
            if (!AA::BillNames(g_atm.Get(), g_names) || g_names.size() < 3) return Fail("the screen has no three bills"), false;
            Say(kC, "at");
            g_phase = 2;
            return false;
        }
        return Seen("ready");
    }
    case Op::Ask: {
        if (g_phase == 0) {
            Say(kC, "ask " + leg + " " + WhatOf(st.item));
            g_phase = 1;
            return false;
        }
        std::string rest;
        if (!DC::SeenRestOf(std::string(kH) + "made " + leg + " ", &rest)) return false;
        const uint32_t eid = static_cast<uint32_t>(std::strtoul(rest.c_str(), nullptr, 10));
        (st.item == Item::Box ? g_boxEid : st.item == Item::Basket ? g_basketEid : g_billEid) = eid;
        return true;
    }
    case Op::Take: {
        if (g_phase == 0) {
            void* const bill = Actor(g_billEid);
            if (!bill) return false;
            if (!AA::TakeByHand(me, bill)) return Fail("the bill could not be taken"), false;
            g_phase = 1;
            return false;
        }
        return AA::HandHolds(me, NameOf(st.item));
    }
    case Op::Go:
        if (g_phase == 0) {
            Say(kC, "go " + leg);
            g_phase = 1;
            return false;
        }
        return Seen("go " + leg);
    case Op::Stage:
        if (g_phase == 0) {
            if (!coop::dev::drill_hand::TakeIntoHandNow(NameOf(st.item).c_str(), L"prop_C"))
                return Fail("the hand did not take a staged bill"), false;
            g_phase = 1;
            return false;
        }
        return AA::HandHolds(me, NameOf(st.item));
    case Op::Use: {
        void* const atm = g_atm.Get();
        if (!atm || !AA::UseHeld(atm, me, nullptr)) return Fail("the held bill's use on the ATM did not run"), false;
        return true;
    }
    case Op::UseAndStow: {
        // The put-away goes in the tick of the use, before any answer can arrive.
        void* const atm = g_atm.Get();
        const uint32_t asked = AI::Read().depositsAsked;
        g_kept0 = AI::Read().keptBills;
        if (!atm || !AA::UseHeld(atm, me, nullptr) || AI::Read().depositsAsked == asked)
            return Fail("the bill's use asked nothing of the host"), false;
        if (!E::InvokeMainPlayerSimulateDrop(me, false, false, false) || !HandEmpty())
            return Fail("the game's put-away did not empty the hand"), false;
        return true;
    }
    case Op::Kept: return AI::Read().keptBills != g_kept0;
    case Op::PutAway:
    case Op::DropWorld:
        if (g_phase == 0) {
            if (st.op == Op::PutAway && HandEmpty()) return true;
            if (!E::InvokeMainPlayerSimulateDrop(me, false, false, st.op == Op::DropWorld))
                return Fail("the game's drop did not run"), false;
            g_phase = 1;
            return false;
        }
        return HandEmpty();
    case Op::DropTakeBack:
        if (g_phase == 0) {
            g_intents0 = PDI::dev::IntentsSent();
            if (!E::InvokeMainPlayerSimulateDrop(me, false, false, true)) return Fail("the game's drop did not run"), false;
            g_phase = 1;
            return false;
        }
        if (g_phase == 1) {
            // The drop's intent on the wire, and the host's answer not yet here: the take-back follows it on the ordered lane.
            if (PDI::dev::IntentsSent() == g_intents0) return false;
            void* const bill = Dropped(me, NameOf(st.item));
            if (!bill || !AA::TakeByHand(me, bill)) return Fail("the dropped bill could not be taken back"), false;
            g_phase = 2;
            return false;
        }
        return AA::HandHolds(me, NameOf(st.item));
    case Op::PutBox: {
        void* const pack = Actor(g_boxEid);
        void* const hand = HB::LocalHandActor();
        if (!pack || !hand) return Fail("the backpack's mirror or the hand is gone"), false;
        if (!RD::UseWithRun(me, pack, hand)) return Fail("the put into the backpack did not run"), false;
        return true;
    }
    case Op::Throw: {
        void* const basket = Actor(g_basketEid);
        if (!basket) return false;
        if (g_phase == 0) {
            g_aimer.Begin(1);
            g_phase = 1;
            return false;
        }
        ue_wrap::FVector stand{};
        char why[200] = {};
        E::TryGetActorLocation(me, stand);
        switch (g_aimer.Tick(me, basket, stand, why, sizeof(why))) {
        case CID::Aimer::State::Working: return false;
        case CID::Aimer::State::Failed: return Fail(why), false;
        case CID::Aimer::State::Aimed: break;
        }
        if (!DV::Throw(me)) return Fail("the game's throw did not run"), false;
        return true;
    }
    case Op::Equip:
        if (g_phase == 0) {
            void* const pack = Actor(g_boxEid);
            if (!pack || !DP::PressOption(me, pack, DP::kOptionEquip))
                return Fail("the backpack's equip option did not run"), false;
            g_phase = 1;
            return false;
        }
        return CAR::dev::PendingId() == 0 && !Actor(g_boxEid);  // the host's grant ends the pack's prop
    case Op::Ok:
        if (!Seen("ok " + leg)) return false;
        RD::LowerRun();
        return true;
    case Op::Save:
        if (g_phase == 0) {
            Say(kC, "save");
            g_phase = 1;
        }
        return false;  // the rig restarts the host on its own line
    }
    return false;
}

}  // namespace

void ClientTick(coop::net::Session& s, void* me) {
    if (g_over) return;
    if (Seen("end")) {
        g_over = true;
        return;
    }
    const Step* script = kWays;
    size_t count = sizeof(kWays) / sizeof(kWays[0]);
    if (TheMode() == Mode::Restart) {
        script = g_life == 1 ? kRestartFirst : kRestartSecond;
        count = g_life == 1 ? sizeof(kRestartFirst) / sizeof(kRestartFirst[0]) : sizeof(kRestartSecond) / sizeof(kRestartSecond[0]);
    }
    if (g_at >= count) {
        g_over = true;
        return;
    }
    if (g_stepAt == 0) g_stepAt = coop::net::NowMs();
    const Step& st = script[g_at];
    if (Run(s, me, st)) {
        UE_LOGI("%sclient: step %zu (leg '%s') done", kHead, g_at, st.leg);
        return Next();
    }
    // A saved first life waits for the rig's restart; every other step ends on its own event.
    if (st.op != Op::Save && coop::net::NowMs() - g_stepAt > kStepBoundMs) {
        char why[120];
        std::snprintf(why, sizeof(why), "step %zu of leg '%s' never finished", g_at, st.leg);
        Fail(why);
    }
}

void ClientReset() {
    if (g_at > 0) g_life = 2;  // the host went away after the first life's steps: the next session is the second
    g_at = 0;
    g_phase = 0;
    g_stepAt = 0;
    g_over = false;
    if (g_walk) coop::director::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
    g_atm.Set(nullptr);
    g_names.clear();
    g_billEid = g_boxEid = g_basketEid = 0;
    RD::LowerRun();
}

}  // namespace coop::dev::money_drill::detail
