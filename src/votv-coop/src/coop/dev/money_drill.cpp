// coop/dev/money_drill.cpp -- see coop/dev/money_drill.h. The drill's entry, the verdict and the HOST's half, which stands what
// slot 1 asks for and judges each leg at its own event; slot 1's steps are money_drill_client.cpp.

#include "coop/dev/money_drill.h"

#include "money_drill_detail.h"

#include "atm_drill_acts.h"                             // the ATM and the places by it (co-located private header)
#include "coffee_drill_detail.h"                        // SpawnProp
#include "container_intent_drill_throw_into.h"          // CallDingus
#include "container_intent_drill_throw_into_spawn.h"    // SpawnBasket

#include "coop/cheats/cheat_rights.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/container_fixture.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/drill_packs.h"
#include "coop/element/registry.h"
#include "coop/items/atm_intent.h"
#include "coop/items/inventory_wire.h"
#include "coop/items/money_counts.h"
#include "coop/items/player_profile.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/player_profile_store.h"
#include "coop/player/players_registry.h"
#include "coop/player/profile_world_saves.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster.h"
#include "coop/props/container_arming.h"
#include "coop/props/container_birth.h"
#include "coop/props/container_contents_io.h"
#include "coop/props/container_contents_sync.h"
#include "coop/props/prop_drop_intent.h"
#include "coop/props/prop_key_index.h"
#include "coop/session/player_handshake.h"

#include "ue_wrap/actors/container_inventory.h"
#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"  // DestroyActor: what the host filed into a container leaves its world
#include "ue_wrap/world/economy.h"
#include "ue_wrap/world/world_singleton.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace coop::dev::money_drill {
namespace detail {
namespace {

namespace AA = coop::dev::atm_drill_acts;
namespace AI = coop::atm_intent;
namespace CB = coop::props::container_birth;
namespace CA = coop::props::container_arming;
namespace CC = coop::props::container_contents_sync;
namespace CF = coop::dev::container_fixture;
namespace DC = coop::dev::drill_chat;
namespace DP = coop::dev::drill_packs;
namespace E  = ue_wrap::engine;
namespace MC = coop::money_counts;
namespace N  = coop::net;
namespace PS = coop::player_profile_store;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
namespace SR = ue_wrap::save_record;

constexpr const char* kVerdict = "money";
constexpr uint8_t kGuest = 1;

bool g_ended = false;

// The counts as they stood when slot 1 said the leg starts.
struct Base {
    AI::Counts ai{};
    int32_t points = 0;
    uint32_t refusals = 0, takesBack = 0, births = 0;
    size_t held = 0;  // records in the leg's container
    uint32_t work = 0;  // slot 1's count of work bills
    uint32_t gone = 0, expired = 0;  // the host's waits for a thrown container's contents that ended without them
};
Base g_base;
std::string g_leg;       // the leg being judged
bool g_judged = true;
std::string g_asked;     // the last ask handled
std::string g_making;    // the ask whose actor waits for its element id
std::string g_makingLeg;
ue_wrap::CachedObjRef g_made, g_pack, g_basket;
bool g_dinged = false;  // the basket was told to turn its box on
ue_wrap::CachedObjRef g_born;   // the box slot 1 last dropped into the host's world
ue_wrap::CachedObjRef g_inner;  // the box the host fills before it goes into a backpack
std::wstring g_nestName;        // the bill that box gets
int g_nest = 0;                 // 0 none, 1 the box waits for its slot, 2 the backpack for its own, 3 the backpack to be told
uint32_t g_births = 0;   // drops of slot 1 the host accepted
uint64_t g_stepAt = 0;
uint64_t g_saveAt = 0;
int g_save = 0;          // 0 not asked, 1 waits for the profile, 2 waits for the write
uint32_t g_written0 = 0;
bool g_readied = false;

void OnBirth(uint8_t slot, coop::prop_drop_intent::BirthSource, const std::wstring&, const std::wstring& cls, void* actor) {
    if (slot != kGuest) return;
    ++g_births;
    if (cls == DP::kBoxClass) g_born.Set(actor);
}

bool HoldsMoney(const std::vector<SR::SaveRecord>& records) {
    for (const SR::SaveRecord& r : records) {
        std::wstring own;
        if (SR::RecordName(r, own) && MC::IsMoneyName(own)) return true;
    }
    return false;
}

bool Late(uint64_t since) { return N::NowMs() - since > kStepBoundMs; }

std::wstring Wide(const std::string& s) { return std::wstring(s.begin(), s.end()); }

size_t Held(void* container) {
    size_t count = 0;
    uint64_t digest = 0;
    return container && CF::Contents(container, &count, &digest) ? count : 0;
}

void* Atm() {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(kGuest);
    void* const body = rp ? rp->GetActor() : nullptr;
    ue_wrap::FVector at{};
    return body && E::TryGetActorLocation(body, at) ? AA::NearestAtm(at) : nullptr;
}

// What slot 1 asks for: `what` is a box, a basket, "nest <bill name>" (a backpack that holds a box with that bill) or a
// bill's name.
void Make(const std::string& leg, const std::string& what) {
    void* const atm = Atm();
    if (!atm) return End(RV::Outcome::Invalid, "no ATM by slot 1");
    ue_wrap::FVector atAtm{};
    E::TryGetActorLocation(atm, atAtm);
    void* made = nullptr;
    if (what.rfind("nest ", 0) == 0) {
        if (CF::Spawn(DP::kBoxPath, AA::SpotBy(atm, 60.f, -kBoxSideCm, 90.f), made) != CF::Spawned::Ok)
            return End(RV::Outcome::Invalid, "the host could not stand the box of '" + what + "'");
        g_inner.Set(made);
        g_nestName = Wide(what.substr(5));
        g_nest = 1;
        g_makingLeg = leg;
        g_stepAt = N::NowMs();
        return;
    }
    if (what == "box") {
        if (CF::Spawn(DP::kPackPath, AA::SpotBy(atm, 0.f, kBoxSideCm, 30.f), made) != CF::Spawned::Ok) made = nullptr;
        g_pack.Set(made);
    } else if (what == "basket") {
        made = coop::dev::container_intent_drill::detail::into::SpawnBasket(AA::SpotBy(atm, kBasketOutCm, 0.f, 20.f), atAtm);
        g_basket.Set(made);
    } else {
        made = coop::dev::coffee_drill::detail::SpawnProp(L"prop_C", AA::SpotBy(atm, 0.f, kBillSideCm, 30.f), Wide(what).c_str());
    }
    if (!made) return End(RV::Outcome::Invalid, "the host could not stand '" + what + "'");
    g_made.Set(made);
    g_making = what;
    g_makingLeg = leg;
    g_stepAt = N::NowMs();
}

// The box gets its bill by the game's own put-in once its contents slot is bound, then goes into a backpack the same way;
// the backpack is told once the lane has published it. Neither the bill nor the box stays in the host's world.
void Nest() {
    if (!g_nest) return;
    void* const box = g_inner.Get();
    if (g_nest == 1) {
        if (!box) return End(RV::Outcome::Invalid, "the box to fill is gone");
        if (!CF::SlotBound(box)) {
            if (Late(g_stepAt)) End(RV::Outcome::Invalid, "the box to fill never bound its contents slot");
            return;
        }
        ue_wrap::FVector at{};
        E::TryGetActorLocation(box, at);
        void* const bill = coop::dev::coffee_drill::detail::SpawnProp(L"prop_C", {at.X, at.Y, at.Z + 60.f}, g_nestName.c_str());
        const bool took = bill && CF::AddObject(box, bill);
        if (bill) E::DestroyActor(bill);
        void* pack = nullptr;
        if (!took || CF::Spawn(DP::kPackPath, {at.X, at.Y, at.Z + 30.f}, pack) != CF::Spawned::Ok)
            return End(RV::Outcome::Invalid, "the box did not take the bill, or the backpack for it did not spawn");
        g_made.Set(pack);
        g_nest = 2;
        return;
    }
    void* const outer = g_made.Get();
    if (!outer) return End(RV::Outcome::Invalid, "the backpack for the box is gone");
    if (g_nest == 2) {
        if (!CF::SlotBound(outer)) {
            if (Late(g_stepAt)) End(RV::Outcome::Invalid, "the backpack for the box never bound its contents slot");
            return;
        }
        if (!box || !CF::AddObject(outer, box)) return End(RV::Outcome::Invalid, "the backpack did not take the box");
        E::DestroyActor(box);
        g_nest = 3;
        return;
    }
    const auto eid = coop::element::Registry::Get().EidForActor(outer);
    if (eid == coop::element::kInvalidId || !CC::SentBaselineKnown(eid) || Held(outer) != 1) {
        if (Late(g_stepAt)) End(RV::Outcome::Invalid, "the backpack with the box was never published");
        return;
    }
    g_nest = 0;
    Say(kH, "made " + g_makingLeg + " " + std::to_string(static_cast<uint32_t>(eid)));
}

// The stood thing is told once its element id and, for a container, its contents slot are there. A basket is told once it
// takes things: its box is off from spawn and the container's own dingus(), which the game runs after a use of it, turns it on.
void TellMade() {
    if (g_making.empty()) return;
    void* const made = g_made.Get();
    if (!made) return End(RV::Outcome::Invalid, "the thing the host stood for '" + g_making + "' is gone");
    const auto eid = coop::element::Registry::Get().EidForActor(made);
    const bool container = g_making == "box" || g_making == "basket";
    if (eid == coop::element::kInvalidId || (container && !CF::SlotBound(made))) {
        if (Late(g_stepAt)) End(RV::Outcome::Invalid, "what the host stood for '" + g_making + "' never became ready");
        return;
    }
    if (g_making == "basket" && !CA::IsArmed(made)) {
        if (!g_dinged && !coop::dev::container_intent_drill::detail::into::CallDingus(made))
            return End(RV::Outcome::Invalid, "the basket's dingus did not run");
        g_dinged = true;
        if (Late(g_stepAt)) End(RV::Outcome::Invalid, "the basket's box never turned on");
        return;
    }
    Say(kH, "made " + g_makingLeg + " " + std::to_string(static_cast<uint32_t>(eid)));
    g_making.clear();
}

// Slot 1's count of work bills, the ones the k2 legs pay with; 0 when the screen's list does not read.
uint32_t WorkCount() {
    std::vector<std::wstring> names;
    void* const atm = Atm();
    return atm && AA::BillNames(atm, names) && names.size() >= 3 ? MC::dev::Count(kGuest, names[1]) : 0;
}

// The key slot 1 says for the bill it announced in `leg`; empty until it does.
std::wstring SaidKey(const char* leg) {
    std::string rest;
    return DC::SeenRestOf(std::string(kC) + "key " + leg + " ", &rest) ? Wide(rest) : std::wstring();
}

// The stored profile of slot 1 carries a record named `name`.
bool ProfileHolds(const std::wstring& name) {
    const std::string& guid = coop::player_handshake::GuidForSlot(kGuest);
    std::vector<uint8_t> blob;
    coop::player_profile::Profile profile;
    if (guid.empty() || PS::Get(guid, blob) != PS::Found::Yes || !coop::inventory_wire::Deserialize(blob, profile)) return false;
    bool found = false;
    coop::player_profile::ForEachRecord(profile, [&](const SR::SaveRecord& r) {
        std::wstring own;
        if (SR::RecordName(r, own) && _wcsicmp(own.c_str(), name.c_str()) == 0) found = true;
    });
    return found;
}

// The game's own save, as its save button makes it.
bool CallSave() {
    void* const gm = ue_wrap::world_singleton::Gamemode();
    void* const fn = gm ? R::FindFunction(R::ClassOf(gm), L"save") : nullptr;
    ue_wrap::ParamFrame f(fn);
    return f.valid() && f.Set<bool>(L"quicksave", false) && f.Set<bool>(L"bypassEvent", false) &&
           f.Set<bool>(L"overwriteSubsave", false) && ue_wrap::Call(gm, f);
}

// Restart, life 1: once the profile holds the staged bill the world is saved, and the save's write is what the rig restarts on.
void Save() {
    if (g_save == 1) {
        std::vector<std::wstring> names;
        void* const atm = Atm();
        if (!atm || !AA::BillNames(atm, names)) return End(RV::Outcome::Invalid, "the screen's bill list does not read");
        if (!ProfileHolds(names.back())) {
            if (Late(g_saveAt)) End(RV::Outcome::Invalid, "the guest's profile never carried the staged bill");
            return;
        }
        g_written0 = coop::profile_world_saves::Written();
        if (!CallSave()) return End(RV::Outcome::Invalid, "the host's save did not run");
        g_save = 2;
        g_saveAt = N::NowMs();
        return;
    }
    if (g_save != 2) return;
    if (coop::profile_world_saves::Written() == g_written0) {
        if (Late(g_saveAt)) End(RV::Outcome::Invalid, "the host's save was never written");
        return;
    }
    g_save = 3;
    UE_LOGI("%shost life 1 DONE", kHead);
}

void Start(const std::string& leg) {
    g_leg = leg;
    g_judged = false;
    g_stepAt = N::NowMs();
    g_base = Base{};
    g_base.ai = AI::Read();
    ue_wrap::economy::ReadPoints(&g_base.points);
    g_base.refusals = MC::dev::Refusals();
    g_base.takesBack = MC::dev::TakesBack();
    g_base.births = g_births;
    g_base.held = Held(leg == "t" ? g_basket.Get() : g_pack.Get());
    g_base.work = WorkCount();
    g_base.gone = CB::EndedGone();
    g_base.expired = CB::EndedExpired();
    g_born.Reset();
    Say(kH, "go " + leg);
}

void Done(const std::string& leg, const std::string& why) {
    g_judged = true;
    UE_LOGI("%shost: leg %s holds: %s", kHead, leg.c_str(), why.c_str());
    if (leg == "j" || leg == "g2") return End(RV::Outcome::Pass, "every leg held; the last: " + why);
    Say(kH, "ok " + leg);
}

void Failed(const std::string& leg, const std::string& why) { End(RV::Outcome::Fail, "leg " + leg + ": " + why); }

// The leg's verdict at the event that decides it; the bound says INVALID only.
void Judge() {
    if (g_judged) return;
    const std::string& leg = g_leg;
    const AI::Counts c = AI::Read();
    const uint32_t paid = c.depositsPaid - g_base.ai.depositsPaid, uncounted = c.refusedUncounted - g_base.ai.refusedUncounted,
                   refusals = MC::dev::Refusals() - g_base.refusals, back = MC::dev::TakesBack() - g_base.takesBack,
                   births = g_births - g_base.births, kept = c.keptBills - g_base.ai.keptBills;
    int32_t now = 0;
    ue_wrap::economy::ReadPoints(&now);
    char facts[200];
    std::snprintf(facts, sizeof(facts), "paid %u, not counted %u, kept %u, balance %d from %d, refusals %u, births %u", paid,
                  uncounted, kept, now, g_base.points, refusals, births);
    const std::string said = facts;
    if (leg == "a" || leg == "b" || leg == "g1") {
        if (paid || now > g_base.points) return Failed(leg, "a bill the host counts none of was paid: " + said);
        if (uncounted) return Done(leg, said);
    } else if (leg == "d") {
        if (births) return Failed(leg, "the staged bill's drop was born in the host's world: " + said);
        if (refusals) return Done(leg, said);
    } else if (leg == "h") {
        if (uncounted) return Failed(leg, "the bill taken back was not counted again: " + said);
        if (paid) {
            if (!back) return End(RV::Outcome::Invalid, "the bill was not taken back from the host's world");
            return Done(leg, said);
        }
    } else if (leg == "i") {
        if (uncounted) return Failed(leg, "the second offer of a kept bill was refused: " + said);
        if (paid) {
            if (!kept) return End(RV::Outcome::Invalid, "the bill was paid before it was put away");
            return Done(leg, said);
        }
    } else if (leg == "p") {
        if (refusals) return Failed(leg, "the put of a counted bill was refused: " + said);
        std::vector<std::wstring> names;
        void* const atm = Atm();
        if (!atm || !AA::BillNames(atm, names) || names.size() < 3) return End(RV::Outcome::Invalid, "the bill list does not read");
        if (Held(g_pack.Get()) > g_base.held) {  // the count is spent before the insert
            if (MC::dev::Count(kGuest, names[1])) return Failed(leg, "the filed bill is still counted: " + said);
            return Done(leg, said);
        }
    } else if (leg == "s") {
        if (Held(g_pack.Get()) > g_base.held) return Failed(leg, "a staged bill was filed into the backpack: " + said);
        if (refusals) return Done(leg, said);
    } else if (leg == "t") {
        if (refusals) return Failed(leg, "the thrown bill was refused: " + said);
        if (Held(g_basket.Get()) > g_base.held) return Done(leg, said);
    } else if (leg == "k1") {
        const std::wstring key = SaidKey("k1");
        if (!key.empty() && coop::prop_key_index::Find(key))
            return Failed(leg, "the announced staged bill was born in the host's world: " + said);
        if (!key.empty() && refusals) return Done(leg, said);
    } else if (leg == "k2born") {
        if (refusals) return Failed(leg, "the announced counted bill was refused: " + said);
        const std::wstring key = SaidKey("k2born");
        if (!key.empty() && coop::prop_key_index::Find(key)) {
            if (g_base.work != 1) return End(RV::Outcome::Invalid, "the bill was not counted before its announcement");
            if (WorkCount() != 0) return Failed(leg, "the bill was born and is still counted: " + said);
            return Done(leg, said);
        }
    } else if (leg == "k2taken") {  // decided once the host's copy is gone: the take-back is heard with the end
        const std::wstring key = SaidKey("k2born");
        if (!key.empty() && !coop::prop_key_index::Find(key)) {
            if (!back || WorkCount() != g_base.work + 1) return Failed(leg, "the bill taken again was not counted: " + said);
            return Done(leg, said);
        }
    } else if (leg == "e") {  // decided once the host's wait for the thrown box's contents is over
        if (void* const box = g_born.Get()) {
            void* const inv = ue_wrap::container_inventory::InventoryOf(box);
            std::vector<SR::SaveRecord> recs;
            if (inv && coop::props::container_contents_io::ReadRecords(inv, recs) && HoldsMoney(recs))
                return Failed(leg, "the host's copy of the box holds the staged bill: " + said);
            if (!CB::WaitKept(box)) {
                if (CB::EndedGone() != g_base.gone || CB::EndedExpired() != g_base.expired)
                    return End(RV::Outcome::Invalid, "the box's contents never came");
                if (!refusals) return End(RV::Outcome::Invalid, "the staged bill never came with the box's contents");
                return Done(leg, said);
            }
        }
    } else if (leg == "c" || leg == "k2" || leg == "j" || leg == "g2") {
        if (uncounted) return Failed(leg, "a counted bill was refused: " + said);
        if (paid) return Done(leg, said);
    }
    if (Late(g_stepAt)) End(RV::Outcome::Invalid, "leg " + leg + " was never decided: " + said);
}

}  // namespace

Mode TheMode() {
    static const Mode m = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::money_drill);
        return v == "ways" ? Mode::Ways : v == "restart" ? Mode::Restart : Mode::Off;
    }();
    return m;
}

bool Ended() { return g_ended; }

void Say(const char* who, const std::string& what) { DC::Say(std::string(who) + what); }

void End(RV::Outcome outcome, const std::string& why) {
    if (g_ended) return;
    g_ended = true;
    if (outcome == RV::Outcome::Pass) UE_LOGI("%sPASS: %s", kHead, why.c_str());
    else UE_LOGW("%s%s: %s", kHead, outcome == RV::Outcome::Fail ? "FAIL" : "INVALID", why.c_str());
    RV::Say(kVerdict, outcome, "%s", why.c_str());
    // The other peer's wait on this one ends with it.
    Say(coop::roster::LocalIsHost() ? kH : kC, "end");
}

void HostTick(N::Session& s) {
    if (DC::SeenHas(std::string(kC) + "end")) return End(RV::Outcome::Invalid, "slot 1 ended the run (its log says why)");
    if (!g_readied) {
        if (!DC::SeenHas(std::string(kC) + "at")) return;
        if (!s.IsSlotWorldReady(kGuest) || !Atm()) return;
        if (coop::cheats::rights::SenderMayUseMenu(s, kGuest) || coop::cheats::rights::SenderMayCheat(s, kGuest))
            return End(RV::Outcome::Invalid, "the guest's rights open the ways the count closes: run with default rights");
        g_readied = true;
        Say(kH, "ready");
        return;
    }
    std::string rest;
    if (DC::SeenRestOf(std::string(kC) + "ask ", &rest) && rest != g_asked) {
        g_asked = rest;
        const size_t space = rest.find(' ');
        if (space != std::string::npos) Make(rest.substr(0, space), rest.substr(space + 1));
        if (g_ended) return;
    }
    TellMade();
    Nest();
    if (g_ended) return;
    if (g_save == 0 && DC::SeenHas(std::string(kC) + "save")) {
        g_save = 1;
        g_saveAt = N::NowMs();
    }
    Save();
    if (DC::SeenRestOf(std::string(kC) + "go ", &rest) && rest != g_leg) Start(rest);
    Judge();
}

void HostReset() {
    g_base = Base{};
    g_leg.clear();
    g_asked.clear();
    g_making.clear();
    g_makingLeg.clear();
    g_judged = true;
    g_made.Reset();
    g_pack.Reset();
    g_basket.Reset();
    g_dinged = false;
    g_born.Reset();
    g_inner.Reset();
    g_nestName.clear();
    g_nest = 0;
    g_births = 0;
    g_save = 0;
    g_readied = false;
}

}  // namespace detail

namespace {
std::atomic<coop::net::Session*> g_session{nullptr};
bool g_subscribed = false;
}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (detail::TheMode() != detail::Mode::Off && !g_subscribed)
        g_subscribed = coop::prop_drop_intent::SubscribeBirthAccepted(&detail::OnBirth);
}

void Tick() {
    if (detail::TheMode() == detail::Mode::Off || detail::Ended()) return;
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running()) return;
    auto& reg = coop::players::Registry::Get();
    void* const me = reg.Local();
    if (!me) return;
    if (s->role() == coop::net::Role::Host) return detail::HostTick(*s);
    if (reg.LocalPeerId() == 1) detail::ClientTick(*s, me);
}

void OnDisconnect() {
    g_session.store(nullptr, std::memory_order_release);
    detail::HostReset();
    detail::ClientReset();
}

}  // namespace coop::dev::money_drill
