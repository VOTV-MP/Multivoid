// coop/dev/charger_drill_host.cpp -- the host's steps, each started by an event and judged at the guest's report: the host
// puts and the guest sees it; the guest takes, and the host then finds the slot empty; the guest puts the battery it was
// given; an overlap is forced by holding the guest's commit; and the guest comes back to a put it missed. A bound only says
// what was not measured.
//
// The count is of the drill's batteries, each once: loose in the host's world, in either hand, new in either inventory, or
// in a slot of the host's charger. What the world and the inventories held before is left out.

#include "charger_drill_detail.h"

#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/hand_give.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"
#include "coop/save/save_transfer.h"
#include "coop/session/host_world_settle.h"

#include "ue_wrap/engine/engine.h"

#include <cmath>

namespace coop::dev::charger_drill::detail {

namespace {

namespace E = ue_wrap::engine;

constexpr float kFirst = 55.f, kSecond = 10.f, kLast = 70.f;   // the drill's three batteries
constexpr float kAsideCm = 60.f;

enum class St {
    WaitGuest, Bodies, ChargerEid, BatteryEid, Holding, Saw1, Saw2, GuestSpot, GiveEid, Given, Saw3, Held4, Saw4, Gone,
    Joining, Back, Saw5,
};

// What the guest reported: its copy, its new batteries in the inventory, and its hand.
struct Report {
    float b[kSlots] = {-1.f, -1.f, -1.f, -1.f};
    int plugged = 0, inv = 0, hand = 0;
    float invEnergy = -1.f;
};

St g_st = St::WaitGuest;
uint64_t g_since = 0;              // the step's start, for its bound
uint32_t g_number = 0;             // the report asked for
Report g_in, g_seen;
bool g_reported = false, g_arrived = false, g_walked = false, g_back = false;
bool g_lastBattery = false;        // the host's hand is being given the last step's battery
uint32_t g_captures = 0;           // the world captures begun for the guest's slot before it left
ue_wrap::CachedObjRef g_charger, g_battery;
uint32_t g_eid = 0;
std::vector<ue_wrap::CachedObjRef> g_worldBefore;
std::vector<std::wstring> g_hostBefore;

void Go(St st) {
    g_st = st;
    g_since = Now();
}

bool Late(uint64_t bound = kBoundMs) { return g_since && Now() - g_since > bound; }

bool Near(float have, float want) { return (have < 0.f) == (want < 0.f) && std::fabs(have - want) <= 1.f; }

coop::net::Session* g_session = nullptr;

void Ask(Word w, uint32_t slot, St then) {
    ++g_number;
    g_reported = false;
    g_in = Report{};
    Send(w, slot | (g_number << 8));
    Go(then);
}

void Drain() {
    Word w{};
    uint32_t a = 0;
    while (NextWord(w, a)) {
        switch (w) {
        case Word::Arrived: g_arrived = true; g_walked = (a & 1u) != 0; break;
        case Word::Back: g_back = true; break;
        case Word::Missed: Invalid(static_cast<Miss>(a)); break;
        case Word::Slot:
            if ((a >> 16) < static_cast<uint32_t>(kSlots)) g_in.b[a >> 16] = EnergyOfWord(a & 0xFFFFu);
            break;
        case Word::Plugged: g_in.plugged = static_cast<int>(a); break;
        case Word::InvCount: g_in.inv = static_cast<int>(a); break;
        case Word::InvEnergy: g_in.invEnergy = EnergyOfWord(a); break;
        case Word::Hand: g_in.hand = static_cast<int>(a); break;
        case Word::Done:
            if (a == g_number) {
                g_seen = g_in;
                g_reported = true;
            }
            break;
        default: break;
        }
    }
}

// True once the report asked for is in; a bound ends the run.
bool Seen() {
    if (g_reported) return true;
    if (Late()) Invalid(Miss::GuestSilent);
    return false;
}

bool Charger(Slots& out) {
    if (ReadSlots(g_charger.Get(), out)) return true;
    Invalid(Miss::Fields);
    return false;
}

// The host's own new batteries, in its inventory and hand. False when the inventory did not read.
bool HostHas(int& inv, int& hand) {
    std::vector<float> stored;
    if (!InventoryNew(g_hostBefore, stored)) {
        Invalid(Miss::Inventory);
        return false;
    }
    inv = static_cast<int>(stored.size());
    hand = HandBattery(nullptr) ? 1 : 0;
    return true;
}

// Every place counted, said, and failed when the total is not `want`.
bool CountIs(int want, const char* at) {
    Slots s;
    int inv = 0, hand = 0;
    if (!Charger(s) || !HostHas(inv, hand)) return false;
    int slots = 0;
    for (const float b : s.b) slots += b >= 0.f ? 1 : 0;
    const int world = WorldNew(g_worldBefore);
    const int total = world + inv + hand + g_seen.inv + g_seen.hand + slots;
    Fact("count at %s: world=%d host-inventory=%d host-hand=%d guest-inventory=%d guest-hand=%d charger-slots=%d, total %d of %d",
         at, world, inv, hand, g_seen.inv, g_seen.hand, slots, total, want);
    if (total == want) return true;
    Failed("%s: %d batteries where %d are (world %d, host inventory %d, host hand %d, guest inventory %d, guest hand %d, "
           "charger slots %d)",
           at, total, want, world, inv, hand, g_seen.inv, g_seen.hand, slots);
    return false;
}

// A battery of `energy` on the ground between `from` and the charger.
bool LayBattery(const ue_wrap::FVector& from, float energy) {
    ue_wrap::FVector charger{}, spot{};
    if (!E::TryGetActorLocation(g_charger.Get(), charger) || !GroundBetween(from, charger, 0.f, spot)) {
        Invalid(Miss::NoSpot);
        return false;
    }
    g_battery.Set(SpawnBattery(spot, energy));
    if (g_battery.Get()) return true;
    Invalid(Miss::Spawn);
    return false;
}

bool LayHostBattery(float energy, bool last) {
    ue_wrap::FVector me{};
    if (!HandEmpty()) {
        Invalid(Miss::HandNotEmpty);
        return false;
    }
    if (!E::TryGetActorLocation(Me(), me)) {
        Invalid(Miss::HostBody);
        return false;
    }
    g_lastBattery = last;
    if (!LayBattery(me, energy)) return false;
    Go(St::BatteryEid);
    return true;
}

bool GuestAt(ue_wrap::FVector& out) {
    coop::RemotePlayer* const guest = coop::players::Registry::Get().Puppet(kGuestSlot);
    return guest && guest->valid() && guest->TryGetLocation(out);
}

void Setup(const ue_wrap::FVector& me, const ue_wrap::FVector& guest) {
    ue_wrap::FVector spot{};
    if (!HandEmpty()) return Invalid(Miss::HandNotEmpty);
    std::vector<void*> world;
    WorldBatteries(world);
    g_worldBefore.clear();
    for (void* const a : world) {
        ue_wrap::CachedObjRef r;
        r.Set(a);
        g_worldBefore.push_back(r);
    }
    if (!InventoryKeys(g_hostBefore)) return Invalid(Miss::Inventory);
    if (!GroundBetween(me, guest, kAsideCm, spot)) return Invalid(Miss::NoSpot);
    g_charger.Set(SpawnCharger(spot));
    if (!g_charger.Get()) return Invalid(Miss::Spawn);
    Fact("host: a charger between the players, %zu batteries in the world before", g_worldBefore.size());
    Go(St::ChargerEid);
}

void TellCharger() {
    Send(Word::ChargerLow, g_eid & 0xFFFFu);
    Send(Word::ChargerHigh, g_eid >> 16);
}

// Step 1: the host's own put, then what the guest sees.
void PutFirst() {
    if (!PressSlot(g_charger.Get(), 1)) return Invalid(Miss::PressStub);
    Slots s;
    if (!Charger(s)) return;
    if (!Near(s.b[1], kFirst) || !HandEmpty())
        return Failed("step 1: the host's own put left its slot 1 at %.1f, its hand %s", s.b[1],
                      HandEmpty() ? "empty" : "full");
    Ask(Word::Report, 1, St::Saw1);
}

void Judge1() {
    if (!Near(g_seen.b[1], kFirst))
        return Failed("step 1: the guest's copy holds %.1f in slot 1, the host put %.0f", g_seen.b[1], kFirst);
    if (!CountIs(1, "step 1")) return;
    Ask(Word::Take, 1, St::Saw2);
}

// Step 2: the guest's take, then the host's press on the slot it left.
void Judge2() {
    Slots s;
    if (!CountIs(1, "step 2") || !Charger(s)) return;
    if (g_seen.inv != 1 || !Near(g_seen.invEnergy, kFirst))
        return Failed("step 2: the guest's inventory holds %d batteries, the first at %.1f, for one of %.0f", g_seen.inv,
                      g_seen.invEnergy, kFirst);
    if (s.b[1] >= 0.f) return Failed("step 2: the host's slot 1 still holds %.1f after the guest's take", s.b[1]);
    if (!HandEmpty()) return Invalid(Miss::HandNotEmpty);
    if (!PressSlot(g_charger.Get(), 1)) return Invalid(Miss::PressStub);
    if (!CountIs(1, "step 2, the host's press on the emptied slot")) return;
    Go(St::GuestSpot);
}

void Judge3() {
    Slots s;
    if (!Charger(s)) return;
    if (!Near(s.b[3], kSecond))
        return Failed("step 3: the host's slot 3 holds %.1f after the guest put %.0f", s.b[3], kSecond);
    if (g_seen.hand != 0) return Failed("step 3: the guest's hand still holds a battery after its put");
    if (!CountIs(2, "step 3")) return;
    Ask(Word::TakeHeld, 3, St::Held4);
}

// Step 4: the guest has replayed its take and its commit is held: the host's press on the same slot must get nothing.
void Judge4Held() {
    Slots s;
    if (!Charger(s)) return;
    if (g_seen.inv != 2) return Failed("step 4: the guest's take of slot 3 left it with %d batteries, not 2", g_seen.inv);
    if (s.b[3] < 0.f) return Invalid(Miss::CommitNotHeld);
    if (!HandEmpty()) return Invalid(Miss::HandNotEmpty);
    if (!PressSlot(g_charger.Get(), 3)) return Invalid(Miss::PressStub);
    int inv = 0, hand = 0;
    if (!Charger(s) || !HostHas(inv, hand)) return;
    const int world = WorldNew(g_worldBefore);
    if (inv || hand || world || s.b[3] < 0.f) {
        const int total = g_seen.inv + inv + hand + world + (s.b[3] >= 0.f ? 1 : 0);
        return Failed("step 4: one too many -- the host's press took the battery the guest was granted: %d batteries where 2 are "
                      "(world %d, host inventory %d, host hand %d, guest inventory %d, slot 3 %.1f)",
                      total, world, inv, hand, g_seen.inv, s.b[3]);
    }
    Fact("step 4: the host's press on the reserved slot got nothing");
    Ask(Word::Release, 3, St::Saw4);
}

void Judge4() {
    Slots s;
    if (!CountIs(2, "step 4") || !Charger(s)) return;
    if (g_seen.inv != 2 || s.b[3] >= 0.f)
        return Failed("step 4: after the commit the guest holds %d batteries and the host's slot 3 is %.1f", g_seen.inv,
                      s.b[3]);
    LayHostBattery(kLast, true);
}

// Step 5: the put the loading guest missed.
void PutLast() {
    if (!PressSlot(g_charger.Get(), 0)) return Invalid(Miss::PressStub);
    Slots s;
    if (!Charger(s)) return;
    if (!Near(s.b[0], kLast))
        return Failed("step 5: the host's own put while the guest loads left its slot 0 at %.1f", s.b[0]);
    Fact("step 5: the host put %.0f while the guest loads", kLast);
    Go(St::Back);
}

void Judge5() {
    Slots s;
    if (!Charger(s)) return;
    for (int i = 0; i < kSlots; ++i)
        if (!Near(g_seen.b[i], s.b[i]))
            return Failed("step 5: the returned guest's slot %d is %.1f, the host's %.1f", i, g_seen.b[i], s.b[i]);
    if (g_seen.plugged != s.plugged)
        return Failed("step 5: the returned guest's plugged count is %d, the host's %d", g_seen.plugged, s.plugged);
    Passed();
}

}  // namespace

void HostTick(coop::net::Session& session) {
    g_session = &session;
    Drain();
    if (Over()) return;
    switch (g_st) {
    case St::WaitGuest:
        if (!g_since) g_since = Now();
        if (!g_arrived || !session.IsSlotWorldReady(kGuestSlot)) {
            if (Late(kRejoinBoundMs)) Invalid(Miss::GuestNeverReady);
            return;
        }
        if (!g_walked) return Invalid(Miss::GuestWalk);
        return Go(St::Bodies);
    case St::Bodies: {
        // The guest's arrival word can come ahead of its first pose, which is what gives it a body here.
        ue_wrap::FVector me{}, guest{};
        const bool here = Me() && E::TryGetActorLocation(Me(), me);
        if (here && GuestAt(guest)) return Setup(me, guest);
        if (Late()) Invalid(here ? Miss::GuestBody : Miss::HostBody);
        return;
    }
    case St::ChargerEid:
        g_eid = EidOf(g_charger.Get());
        if (!g_eid) {
            if (Late()) Invalid(Miss::NoEid);
            return;
        }
        TellCharger();
        LayHostBattery(kFirst, false);
        return;
    case St::BatteryEid:
        if (!EidOf(g_battery.Get())) {
            if (Late()) Invalid(Miss::NoEid);
            return;
        }
        if (!HoldBattery(g_battery.Get())) return Invalid(Miss::HostHold);
        return Go(St::Holding);
    case St::Holding:
        if (!HandBattery(nullptr)) {
            if (Late()) Invalid(Miss::HostHold);
            return;
        }
        if (!g_lastBattery) return PutFirst();
        g_back = false;
        g_captures = coop::save_transfer::WorldCapturesFor(kGuestSlot);
        Send(Word::Leave);
        return Go(St::Gone);
    case St::Saw1:
        if (Seen()) Judge1();
        return;
    case St::Saw2:
        if (Seen()) Judge2();
        return;
    case St::GuestSpot: {
        ue_wrap::FVector guest{};
        if (!GuestAt(guest)) {
            if (Late()) Invalid(Miss::GuestBody);
            return;
        }
        if (LayBattery(guest, kSecond)) Go(St::GiveEid);
        return;
    }
    case St::GiveEid:
        if (!EidOf(g_battery.Get())) {
            if (Late()) Invalid(Miss::NoEid);
            return;
        }
        coop::hand_give::Give(static_cast<uint8_t>(kGuestSlot), g_battery.Get(), coop::hand_give::Into::Hand);
        return Ask(Word::AwaitHand, 0, St::Given);
    case St::Given:
        if (!Seen()) return;
        if (g_seen.hand != 1) return Invalid(Miss::GuestHold);
        return Ask(Word::Put, 3, St::Saw3);
    case St::Saw3:
        if (Seen()) Judge3();
        return;
    case St::Held4:
        if (Seen()) Judge4Held();
        return;
    case St::Saw4:
        if (Seen()) Judge4();
        return;
    case St::Gone:
        if (session.IsSlotConnected(kGuestSlot)) {
            if (Late()) Invalid(Miss::GuestNeverLeft);
            return;
        }
        return Go(St::Joining);
    case St::Joining:
        // The put comes after the returning guest's world is captured: one made before it would travel in the save itself.
        if (session.IsSlotWorldReady(kGuestSlot)) return Invalid(Miss::LateForJoin);
        if (coop::save_transfer::WorldCapturesFor(kGuestSlot) <= g_captures) {
            if (Late(kRejoinBoundMs)) Invalid(Miss::GuestNeverBack);
            return;
        }
        return PutLast();
    case St::Back:
        if (!g_back || !session.IsSlotWorldReady(kGuestSlot) || !coop::prop_snapshot::IsBracketClosed(kGuestSlot) ||
            coop::join_window_baseline::IsLateWindowOpen(kGuestSlot) || !coop::host_world_settle::Settled()) {
            if (Late(kRejoinBoundMs)) Invalid(Miss::GuestNeverBack);
            return;
        }
        TellCharger();
        return Ask(Word::Report, 0, St::Saw5);
    case St::Saw5:
        if (Seen()) Judge5();
        return;
    }
}

void HostReset() {
    g_st = St::WaitGuest;
    g_since = 0;
    g_number = 0;
    g_captures = 0;
    g_reported = g_arrived = g_walked = g_back = g_lastBattery = false;
    g_charger.Set(nullptr);
    g_battery.Set(nullptr);
    g_eid = 0;
    g_worldBefore.clear();
    g_hostBefore.clear();
}

}  // namespace coop::dev::charger_drill::detail
