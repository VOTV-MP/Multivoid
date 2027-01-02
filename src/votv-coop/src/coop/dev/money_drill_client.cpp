// coop/dev/money_drill_client.cpp -- slot 1's half of the money drill: a script of the player's own verbs, each step ended by the
// event that says it is done. See coop/dev/money_drill.h; the host judges in money_drill.cpp.

#include "money_drill_detail.h"

#include "atm_drill_acts.h"                   // the ATM, the held item's use, the pickup (co-located private header)
#include "coffee_drill_detail.h"              // SpawnProp
#include "container_intent_drill_throw.h"     // Aimer: the camera on a basket's opening
#include "container_intent_drill_throw_into.h"  // ReadTriggerBox
#include "container_route_drill_detail.h"     // UseWithRun: a held item put into a container
#include "drive_drill_verbs.h"                // Throw

#include "coop/dev/container_fixture.h"
#include "coop/dev/director/aimed_grab.h"
#include "coop/dev/director/director.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/drill_hand.h"
#include "coop/dev/drill_packs.h"
#include "coop/element/registry.h"
#include "coop/items/atm_intent.h"
#include "coop/net/net_clock.h"
#include "coop/player/hand_item.h"
#include "coop/props/container_act_request.h"
#include "coop/props/container_arming.h"
#include "coop/props/container_contents_io.h"
#include "coop/props/prop_drop_intent.h"
#include "coop/props/prop_echo_suppress.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/actors/container_inventory.h"
#include "ue_wrap/actors/container_view.h"
#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"  // DestroyActor
#include "ue_wrap/engine/engine_player_verbs.h"

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace coop::dev::money_drill::detail {
namespace {

namespace AA  = coop::dev::atm_drill_acts;
namespace AI  = coop::atm_intent;
namespace CAR = coop::props::container_act_request;
namespace CF  = coop::dev::container_fixture;
namespace CID = coop::dev::container_intent_drill::detail;
namespace cio = coop::props::container_contents_io;
namespace CV  = ue_wrap::container_view;
namespace SR  = ue_wrap::save_record;
namespace DC  = coop::dev::drill_chat;
namespace DP  = coop::dev::drill_packs;
namespace DR  = coop::director;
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
                          Ok, Save, TakeBox, HoldBox, UnpackBill, HoldBill, SetDown, Announce, Retake, StageInBox };
enum class Item : uint8_t { None, Small, Work, Big, Box, Basket, Nest };  // Nest: a box with a work bill, in a shared backpack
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
    {Op::Ask, "c", Item::Nest}, {Op::TakeBox, "c", Item::None}, {Op::HoldBox, "c", Item::None}, {Op::UnpackBill, "c", Item::Work},
    {Op::PutAway, "c", Item::None}, {Op::HoldBill, "c", Item::Work}, {Op::Go, "c", Item::None}, {Op::Use, "c", Item::None},
    {Op::Ok, "c", Item::None},
    {Op::Stage, "k1", Item::Big}, {Op::SetDown, "k1", Item::Big}, {Op::Go, "k1", Item::None}, {Op::Announce, "k1", Item::None},
    {Op::Ok, "k1", Item::None},
    {Op::Ask, "k2born", Item::Work}, {Op::Take, "k2born", Item::Work}, {Op::SetDown, "k2born", Item::Work},
    {Op::Go, "k2born", Item::None}, {Op::Announce, "k2born", Item::None}, {Op::Ok, "k2born", Item::None},
    {Op::Go, "k2taken", Item::None}, {Op::Retake, "k2taken", Item::Work}, {Op::Ok, "k2taken", Item::None},
    {Op::Go, "k2", Item::None}, {Op::Use, "k2", Item::None}, {Op::Ok, "k2", Item::None},
    {Op::HoldBox, "e", Item::None}, {Op::StageInBox, "e", Item::Big}, {Op::Go, "e", Item::None}, {Op::DropWorld, "e", Item::None},
    {Op::Ok, "e", Item::None},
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
uint32_t g_billEid = 0, g_boxEid = 0, g_basketEid = 0, g_outerEid = 0;
uint32_t g_intents0 = 0, g_kept0 = 0, g_takes0 = 0;
std::set<std::wstring> g_billKeys0;  // the pocket's bills of the name before the box is unpacked
std::wstring g_billKey;              // the one the box gave
ue_wrap::CachedObjRef g_setDown;     // the world bill only this copy holds
std::unique_ptr<DR::AimedGrab> g_grab;
CID::Aimer g_aimer;

void Fail(const std::string& why) { End(RV::Outcome::Invalid, why); }

std::wstring NameOf(Item item) {
    if (g_names.size() < 3) return {};
    return item == Item::Small ? g_names[0] : item == Item::Work ? g_names[1] : item == Item::Big ? g_names.back() : std::wstring();
}
std::string Narrow(const std::wstring& w) { return std::string(w.begin(), w.end()); }
std::string WhatOf(Item item) {
    if (item == Item::Nest) return "nest " + Narrow(NameOf(Item::Work));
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

// Every live prop_C of `name` in this copy's world, one born earlier in this same call among them.
std::set<void*> Named(const std::wstring& name) {
    struct Find {
        const std::wstring* name;
        std::set<void*> all;
    } f{&name, {}};
    ue_wrap::object_index::DrainAll();
    if (void* const cls = ue_wrap::object_index::ClassByName(L"prop_C"))
        ue_wrap::object_index::ForEachInstanceOfKind(cls, [](void* ctx, void* obj, int32_t) {
            auto* const q = static_cast<Find*>(ctx);
            if (!R::IsLive(obj) || R::NameStartsWith(R::NameOf(obj), L"Default__")) return;
            if (_wcsicmp(ue_wrap::prop::GetPropNameString(obj).c_str(), q->name->c_str()) == 0) q->all.insert(obj);
        }, &f);
    return f.all;
}

// The held bill dropped by the game's own drop, its new world actor marked as this copy's own in the same call, so the drop
// is never told: a world bill the host has not heard of. Null when no new bill came of the drop.
void* DropUntold(void* me, const std::wstring& name) {
    const std::set<void*> before = Named(name);
    if (!E::InvokeMainPlayerSimulateDrop(me, false, false, true)) return nullptr;
    for (void* const bill : Named(name)) {
        if (before.count(bill)) continue;
        coop::prop_echo_suppress::MarkMirrorSpawn(bill);
        return bill;
    }
    return nullptr;
}

// The place of the first record of `container` with class `cls` or, with no `cls`, named `name`; -1 for none.
int32_t RecordAt(void* container, const wchar_t* cls, const std::wstring& name) {
    void* const inv = container ? ue_wrap::container_inventory::InventoryOf(container) : nullptr;
    std::vector<SR::SaveRecord> recs;
    if (!inv || !cio::ReadRecords(inv, recs)) return -1;
    for (size_t i = 0; i < recs.size(); ++i) {
        std::wstring own;
        if (cls ? recs[i].className == cls : SR::RecordName(recs[i], own) && _wcsicmp(own.c_str(), name.c_str()) == 0)
            return static_cast<int32_t>(i);
    }
    return -1;
}

// The keys of the pocket's records of class `cls`, named `name` when one is given.
std::set<std::wstring> PocketKeys(const wchar_t* cls, const std::wstring& name) {
    std::set<std::wstring> keys;
    ue_wrap::inventory::LivePersonalStore store;
    if (!ue_wrap::inventory::ReadLivePersonalStore(store)) return keys;
    for (const SR::SaveRecord& r : store.records) {
        std::wstring own;
        if (r.className == cls && (name.empty() || (SR::RecordName(r, own) && _wcsicmp(own.c_str(), name.c_str()) == 0)))
            keys.insert(r.key);
    }
    return keys;
}

// The pocket's record of `key` into the hand by the player's own verbs, in one tick: the inventory's take-out, which makes
// the actor at the player, and the pickup of that actor.
bool HoldFromPocket(void* me, const wchar_t* cls, const std::wstring& key) {
    void* const out = DV::TakeOut(cls, key);
    return out && AA::TakeByHand(me, out);
}

bool HandIsBox() {
    void* const hand = HB::LocalHandActor();
    return hand && R::ClassNameOf(hand) == DP::kBoxClass;
}

// The slot of record `index` on the open screen pressed, as a click does. False while the screen has no such slot yet.
bool PressRecord(int32_t index) {
    void* const slot = CV::SlotById(CV::InventoryScreen(), index);
    if (!slot) return false;
    if (!CV::PressSlot(slot)) Fail("the slot's press did not run");
    return true;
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
        (st.item == Item::Box      ? g_boxEid
         : st.item == Item::Basket ? g_basketEid
         : st.item == Item::Nest   ? g_outerEid
                                   : g_billEid) = eid;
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
            if (!coop::props::container_arming::IsArmed(basket)) return false;  // the host's flag turns this copy's box on
            // Down at the box the basket takes things by: a throw across its opening flies over it.
            CID::into::TriggerBox box;
            if (!CID::into::ReadTriggerBox(basket, box)) return Fail("the basket's overlap box does not read"), false;
            g_aimer.BeginAt(1, box.loc);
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
    case Op::TakeBox: {  // the box out of the shared backpack: the take asked of the host, and committed
        void* const outer = Actor(g_outerEid);
        if (g_phase == 0) {
            if (!outer || RecordAt(outer, DP::kBoxClass, {}) < 0) return false;
            if (!CV::Open(outer)) return Fail("the shared backpack's screen did not open"), false;
            g_phase = 1;
            return false;
        }
        if (g_phase == 1) {
            if (CV::Viewed() != outer) return false;
            g_takes0 = CAR::dev::LastTake().count;
            if (!PressRecord(RecordAt(outer, DP::kBoxClass, {}))) return false;
            if (CAR::dev::PendingId() == 0) return Fail("the press on the box asked the host nothing"), false;
            g_phase = 2;
            return false;
        }
        if (CAR::dev::PendingId() != 0) return false;
        const CAR::dev::Take t = CAR::dev::LastTake();
        if (t.count == g_takes0 || !t.committed) return Fail("the take of the box was not committed"), false;
        CV::Close();
        return true;
    }
    case Op::HoldBox:
        if (g_phase == 0) {
            if (!HandEmpty()) return false;  // the host's answer to the last bill takes it out of the hand
            const std::set<std::wstring> keys = PocketKeys(DP::kBoxClass, {});
            if (keys.size() != 1) return Fail("the pocket does not hold one box"), false;
            if (!HoldFromPocket(me, DP::kBoxClass, *keys.begin())) return Fail("the box could not be taken into the hand"), false;
            g_phase = 1;
            return false;
        }
        return HandIsBox();
    case Op::UnpackBill: {  // the held box opened as the hand's use opens it, its bill taken: this copy's own act
        void* const box = HB::LocalHandActor();
        if (!box) return Fail("the box is not in the hand"), false;
        if (g_phase == 0) {
            g_billKeys0 = PocketKeys(L"prop_C", NameOf(st.item));
            if (!CV::Open(box)) return Fail("the held box's screen did not open"), false;
            g_phase = 1;
            return false;
        }
        if (g_phase == 1) {
            if (CV::Viewed() != box) return false;
            const int32_t at = RecordAt(box, nullptr, NameOf(st.item));
            if (at < 0) return Fail("the box taken holds no bill"), false;
            if (!PressRecord(at)) return false;
            g_phase = 2;
            return false;
        }
        g_billKey.clear();
        for (const std::wstring& key : PocketKeys(L"prop_C", NameOf(st.item)))
            if (!g_billKeys0.count(key)) g_billKey = key;
        if (g_billKey.empty()) return false;
        CV::Close();
        return true;
    }
    case Op::HoldBill:
        if (g_phase == 0) {
            if (!HoldFromPocket(me, L"prop_C", g_billKey)) return Fail("the box's bill could not be taken into the hand"), false;
            g_phase = 1;
            return false;
        }
        return AA::HandHolds(me, NameOf(st.item));
    case Op::SetDown: {
        void* const bill = DropUntold(me, NameOf(st.item));
        if (!bill || !HandEmpty()) return Fail("the held bill was not set down as a world bill"), false;
        if (DP::EidOf(bill)) return Fail("the set-down bill is already shared"), false;
        g_setDown.Set(bill);
        return true;
    }
    case Op::Announce: {  // grabbed as the use key takes it: the new-held edge announces a bill the host has not heard of
        void* const bill = g_setDown.Get();
        if (!bill) return Fail("the set-down bill is gone"), false;
        if (g_phase == 0) {
            g_grab = std::make_unique<DR::AimedGrab>(me, bill);
            g_phase = 1;
            return false;
        }
        if (g_phase == 1) {
            const DR::GrabState grab = g_grab->Tick();
            if (grab == DR::GrabState::Working) return false;
            if (grab == DR::GrabState::Failed) return Fail(std::string("the grab of the set-down bill: ") + g_grab->Why()), false;
            g_phase = 2;
            return false;
        }
        if (!DP::EidOf(bill)) return false;  // announced: it has an element of this copy's
        Say(kC, "key " + leg + " " + Narrow(ue_wrap::prop::GetInteractableKeyString(bill)));
        if (!DR::CallOnPlayer(me, L"dropGrabObject")) return Fail("the grab was not let go"), false;
        return true;
    }
    case Op::Retake:  // the announced bill taken again by the hand's pickup: its end is all the host hears
        if (g_phase == 0) {
            void* const bill = g_setDown.Get();
            if (!bill || !AA::TakeByHand(me, bill)) return Fail("the announced bill could not be taken again"), false;
            g_phase = 1;
            return false;
        }
        return AA::HandHolds(me, NameOf(st.item));
    case Op::StageInBox: {  // a bill the host never saw, put into the held box by the game's own put-in
        void* const box = HB::LocalHandActor();
        ue_wrap::FVector at{};
        if (!box || !E::TryGetActorLocation(me, at)) return Fail("the box is not in the hand"), false;
        void* const bill =
            coop::dev::coffee_drill::detail::SpawnProp(L"prop_C", {at.X, at.Y, at.Z + 100.f}, NameOf(st.item).c_str());
        const bool put = bill && CF::AddObject(box, bill);
        if (bill) {
            coop::prop_echo_suppress::MarkIncomingDestroy(bill);
            E::DestroyActor(bill);
        }
        if (!put || RecordAt(box, nullptr, NameOf(st.item)) < 0) return Fail("the held box did not take a staged bill"), false;
        return true;
    }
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
    g_billEid = g_boxEid = g_basketEid = g_outerEid = 0;
    g_billKeys0.clear();
    g_billKey.clear();
    g_setDown.Set(nullptr);
    g_grab.reset();
    RD::LowerRun();
}

}  // namespace coop::dev::money_drill::detail
