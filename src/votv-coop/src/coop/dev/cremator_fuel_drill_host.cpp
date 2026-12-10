// coop/dev/cremator_fuel_drill_host.cpp -- the host's steps of the cremator fuel drill: it names the level's cremator (the one
// nearest its player), writes each arm's fixture through the machine's own verbs, says in a word what it holds when the client's
// work reaches it, and judges the forged records of the cangate arm at the host's own count of the records its field keep took. See coop/dev/cremator_fuel_drill.h.
//
// Each arm names its red: valve -- the client's cremator_valve_ask_off (the press never reaches the host, FAIL at the host);
// burn -- cremator_burn_mark_off on the host (the burn's fuel is told to no client, FAIL at the client);
// fill -- cremator_fill_publish_off on the host (the client's can keeps its old fuel, FAIL at the client); join --
// cremator_fuel_join_off on the host (the joiner's copy shows the machine shut, FAIL at the client); cangate -- item_contents_red
// field_keep_off on the host (a forged record's content lands, FAIL at the host).

#include "cremator_fuel_drill_detail.h"

#include "coffee_drill_detail.h"  // co-located private header: SpawnProp (a prop of a class, named by a row)

#include "coop/dev/drill_marker.h"
#include "coop/element/registry.h"
#include "coop/interactables/cremator_intent.h"
#include "coop/interactables/interactable_sync.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_save_data.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"

#include "ue_wrap/actors/gas_can.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/devices/cremator.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"

#include <cstdio>
#include <string>

namespace coop::dev::cremator_fuel_drill::detail {

namespace CD = coop::dev::coffee_drill::detail;
namespace DM = coop::dev::drill_marker;
namespace C  = ue_wrap::cremator;
namespace GC = ue_wrap::gas_can;
namespace E  = ue_wrap::engine;

namespace {

enum class HS { Start, WaitCan, WaitSeen, Filling, WaitPress, WaitForged, WaitLegs, WaitBurn, Done };
HS g_h = HS::Start;
ue_wrap::CachedObjRef g_machine, g_can;
uint32_t g_word = 0, g_canEid = 0;
uint64_t g_stepAt = 0;
uint32_t g_republishBase = 0;        // the cangate arm: the host's re-publishes of a kept record before the forged records
bool g_legsDone = false;
enum class JS { WaitLeave, WaitPeer };
JS g_j = JS::WaitLeave;

void Go(HS s) {
    g_h = s;
    g_stepAt = Now();
}

bool Late(const char* why, uint64_t boundMs) {
    if (Now() - g_stepAt <= boundMs) return false;
    Invalid("%s", why);
    return true;
}

bool MayStart(coop::net::Session& s) {
    return s.IsSlotWorldReady(1) && coop::prop_snapshot::IsBracketClosed(1) && !coop::join_window_baseline::IsLateWindowOpen(1);
}

// The cremator nearest the host's player, and the word that names it.
bool PickMachine() {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!me || !E::TryGetActorLocation(me, at)) return false;
    const C::Nearest n = C::FindNearestFirebox(at);
    if (!n.actor) {
        Invalid("no cremator with a firebox is loaded on the host");
        return false;
    }
    const std::wstring key = coop::interactable_sync::CrematorKey(n.actor);
    if (key.empty()) {
        Invalid("the nearest cremator has no lane key");
        return false;
    }
    g_machine.Set(n.actor);
    g_word = KeyWord(key);
    Fact("the machine is '%ls' (word %u)", key.c_str(), g_word);
    return true;
}

// An empty can in the machine's trigger, which the machine's own begin-overlap docks under the nozzle.
bool SpawnDockedCan() {
    ue_wrap::FVector at{};
    if (!C::GasTriggerLocation(g_machine.Get(), at)) {
        Invalid("the machine's can trigger does not read");
        return false;
    }
    g_can.Set(CD::SpawnProp(L"prop_gascan_C", at, nullptr));
    if (!g_can.Get() || !GC::WriteAmount(g_can.Get(), 0.f)) {
        Invalid("the can did not spawn or its fuel did not write");
        return false;
    }
    Fact("spawned an empty gas can in the machine's trigger");
    Go(HS::WaitCan);
    return true;
}

// The valve opened or shut by the machine's own function: the field, then updPour, whose watch tells the clients.
bool SetValve(void* c, bool open) { return C::WritePouring(c, open) && C::CallUpdPour(c); }

// The can's element id, once it has one: the first word of a can arm.
bool CanEid() {
    void* const can = g_can.Get();
    if (!can) {
        Invalid("the can left the host's world");
        return false;
    }
    const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(can);
    if (eid == coop::element::kInvalidId) {
        Late("the can never took an element id", kBoundMs);
        return false;
    }
    g_canEid = static_cast<uint32_t>(eid);
    if (g_canEid <= kControlMax || (g_canEid & kKeyBit)) {
        Invalid("the can's element id %u collides with a control or machine word", g_canEid);
        return false;
    }
    return true;
}

void StartValve(coop::net::Session& s) {
    void* const c = g_machine.Get();
    MachineView v;
    if (!C::WriteGasAmount(c, kValveGas) || !SetValve(c, false) || !ReadMachine(c, v) || v.pouring) return Invalid("the valve fixture did not write");
    MarkBase();
    DM::SendToSlot(s, 1, DM::Tag::kCrematorFuel, g_word);
    DM::SendToSlot(s, 1, DM::Tag::kCrematorFuel, kReady);
    Fact("fuel %.1f, valve shut -- named to the client; waiting for its press", v.gas);
    Go(HS::WaitPress);
}

// The valve arm's verdict at the host: the client's press marker is ordered behind its ask, so by the marker the ask is in the
// intent queue; the verdict is said at the drain that empties the slot's queue, when the ask has been run or refused (the
// intent's own answer point, read through its queue so the production code carries no drill listener).
void JudgeValve(coop::net::Session& s) {
    void* const c = g_machine.Get();
    MachineView v;
    if (!c || !ReadMachine(c, v)) return Invalid("the machine left the host's world");
    if (!PeerSaid(kPressed)) {
        Late("the client never pressed the valve", kWalkBoundMs + 2 * kBoundMs);
        return;
    }
    if (!coop::cremator_intent::SlotQueueEmpty(1)) return;   // the ask has not been run or refused yet
    if (!v.pouring) return Fail("the valve press did not reach the host (its valve is still shut)");
    DM::SendToSlot(s, 1, DM::Tag::kCrematorFuel, DataWord(v.pouring, v.nozzle, v.gas));
    Fact("the client's press opened the host's valve (fuel %.1f) -- told the client", v.gas);
    Go(HS::Done);
}

void JudgeFill(coop::net::Session& s) {
    void* const c = g_machine.Get();
    void* const can = g_can.Get();
    MachineView v;
    float amount = 0.f;
    if (!c || !can || !ReadMachine(c, v) || !GC::ReadAmount(can, amount)) return Invalid("the machine or the can left the host's world");
    if (amount < kFillStop) {
        Late("the can never took fuel (the machine did not dock it, or its pour did not reach it)", kBoundMs);
        return;
    }
    if (!SetValve(c, false)) return Invalid("the valve did not shut");
    DM::SendToSlot(s, 1, DM::Tag::kCrematorFuel, DataWord(false, v.nozzle, amount));
    Fact("the machine's pour filled the can to %.1f; the valve is shut -- told the client", amount);
    Go(HS::Done);
}

// The cangate arm's verdict: the forged records are not a drop's, so the host keeps its own content and applies the rest (the
// field claim of item_contents), and re-publishes its own record; both were applied before the client's marker, which
// follows them on the one ordered stream.
void JudgeGate(coop::net::Session& s) {
    void* const can = g_can.Get();
    float amount = 0.f;
    if (!can || !GC::ReadAmount(can, amount)) return Invalid("the can left the host's world");
    if (!PeerSaid(kForged)) {
        Late("the client never forged the records", kBoundMs * 2);
        return;
    }
    const uint32_t kept = coop::prop_save_data::dev::RepublishedOwn() - g_republishBase;
    Fact("the forged records landed: the host kept its own content of %u, its can holds %.1f", kept, amount);
    if (amount < kCanHeld - 0.5f) return Fail("a forged record lowered the can (%.1f, it held %.1f)", amount, kCanHeld);
    if (amount > kCanHeld + 0.5f) return Fail("a forged record changed the can (%.1f, it held %.1f)", amount, kCanHeld);
    if (kept < 1) return Invalid("no forged record reached the field keep (see the host's record lane lines)");
    DM::SendToSlot(s, 1, DM::Tag::kCrematorFuel, DataWord(false, false, amount));
    Go(HS::Done);
}

// ---- the burn arm (a measuring increment) ----
// A prop enters the machine's burn list when its lever's forward finish runs collectObjects(true), which clears the lists and adds
// every actor overlapping the `burning` chamber through addObject (the begin-overlap of the chamber adds later arrivals the same
// way). An actor's give is ((volume / 100 * burnResistance) + 1) * mult * fuelMult * 0.5, with burnResistance and fuelMult read from
// its first material's physical material (coal is 1.0 and 0.5, wood 0.25 and 0.01, the default 0.5 and 0.05), and it is added to
// gasAmount when the actor's health is spent. A prop's volume is the game mode's own measure of its mesh, so one coal's give is
// not known without a run, and the arm measures: once a second it logs the machine's windup, isActive, the chamber's actor count,
// gasAmount and the first actor's health. The arm ends on the burn's own event: the chamber's burning list, which held the coals, is
// empty again (each coal's fuel is added just before it is destroyed, and the windup stays up while the lever is on, so the list
// is the burn's end). The host's fuel is then told by the lane's mark on the list shrinking (an exact send), and the host's word
// follows that send on the one ordered stream: the client says PASS when its copy holds the
// host's fuel, FAIL when it does not. Red: cremator_burn_mark_off on the host (no mark sends, the client's copy keeps its fuel).
int g_burnPhase = 0;          // 0 the client's mirror is awaited, 1 the burn runs
float g_burnFrom = 0.f;       // the machine's fuel when the lever was pulled
bool g_burnSaw = false;       // the chamber's burning list has held an actor
uint64_t g_burnSampleAt = 0;  // when the burn's last sample was logged (a log's pace, never a verdict's)
std::string g_burnSample;     // the last sample, said again by the bound's INVALID

void StartBurn(coop::net::Session& s) {
    void* const c = g_machine.Get();
    ue_wrap::FVector at{};
    void* const chamber = C::BurnVolume(c);
    bool wasOpened = false;
    if (!chamber || !E::TryGetComponentLocation(chamber, at) || !C::ShutDoor(c, wasOpened) || !C::WriteGasAmount(c, 0.f) || !SetValve(c, false))
        return Invalid("the burn fixture did not write (the chamber, the door or the fuel)");
    // The coals are put at the height they rest at: coals dropped from the chamber's centre came to rest 53 to 66 cm below it
    // (measured, the `burning` component's centre at z 5909.2 and the coals at 5843 to 5857), so kBurnRestDz below the centre.
    int spawned = 0;
    for (int i = 0; i < kBurnCoals; ++i)
        if (CD::SpawnProp(L"prop_coal_C", ue_wrap::FVector{at.X + static_cast<float>(i % 4) * 12.f, at.Y + static_cast<float>(i / 4) * 12.f, at.Z + kBurnRestDz}, nullptr)) ++spawned;
    if (spawned < kBurnCoals) return Invalid("only %d of %d coals spawned", spawned, kBurnCoals);
    MarkBase();
    DM::SendToSlot(s, 1, DM::Tag::kCrematorFuel, g_word);
    DM::SendToSlot(s, 1, DM::Tag::kCrematorFuel, kReady);
    Fact("%d coals in the chamber at %.0f cm below its centre, the door shut, fuel 0 -- named to the client", spawned, static_cast<double>(-kBurnRestDz));
    g_burnPhase = 0;
    g_burnSaw = false;
    g_burnSampleAt = 0;
    g_burnSample.clear();
    Go(HS::WaitBurn);
}

void JudgeBurn(coop::net::Session& s) {
    void* const c = g_machine.Get();
    MachineView v;
    bool active = false, anim = false;
    float windup = 0.f;
    if (!c || !ReadMachine(c, v) || !C::ReadActive(c, active) || !C::ReadAnim(c, anim) || !C::ReadWindup(c, windup))
        return Invalid("the machine left the host's world");
    if (g_burnPhase == 0) {
        if (!PeerSaid(kCanSeen)) {
            Late("the client never held the machine", kBoundMs * 2);
            return;
        }
        if (active || anim) return Invalid("the machine was running or its handle moving before the lever was pulled");
        if (!C::CallUseLever(c)) return Invalid("the lever did not run");
        g_burnFrom = v.gas;
        g_burnPhase = 1;
        Go(HS::WaitBurn);
        Fact("the lever is pulled (fuel %.2f)", v.gas);
        return;
    }
    const C::Machine m = C::ReadMachine(c);
    if (m.actors > 0) g_burnSaw = true;
    const uint64_t now = Now();
    if (now - g_burnSampleAt >= 1000) {
        g_burnSampleAt = now;
        char line[200];
        std::snprintf(line, sizeof(line), "windup %.3f, active %d, chamber actors %d, fuel %.3f, first actor's health %.2f", static_cast<double>(windup),
                      active ? 1 : 0, m.actors, static_cast<double>(v.gas), static_cast<double>(m.health0));
        g_burnSample = line;
        Fact("burn sample: %s", line);
    }
    if (g_burnSaw && m.actors <= 0) {
        const float rise = v.gas - g_burnFrom;
        if (rise < kBurnMinRise)
            return Invalid("the burn ended with a rise of %.3f in the fuel, below the %.1f the word can tell from none (last sample: %s)", static_cast<double>(rise),
                           static_cast<double>(kBurnMinRise), g_burnSample.c_str());
        // The mark on the list shrinking sent the fuel in the tick's watch, before this tick: the word follows it on the one ordered stream.
        DM::SendToSlot(s, 1, DM::Tag::kCrematorFuel, DataWord(false, false, v.gas));
        Fact("the burn ended: the fuel rose from %.3f to %.3f -- told the client", static_cast<double>(g_burnFrom), static_cast<double>(v.gas));
        Go(HS::Done);
        return;
    }
    if (Now() - g_stepAt > kBurnBoundMs)
        Invalid("the burn did not end in %d s (last sample: %s)", static_cast<int>(kBurnBoundMs / 1000), g_burnSample.c_str());
}

// The join arm's fixture: the valve open and nothing to pour. The machine's gasAmount is 0 and no can stands under it, so its pour
// timer drains nothing and tells nothing: the only CrematorFuel a joiner can hold is the connect snapshot's, which carries the
// valve (and the nozzle, free). With fuel in it the pour's own marks would carry the valve to the joiner after the snapshot, and
// the red could not fail. The joiner's own save carries gasAmount, so the fuel is not the lane under test.
void StartJoin(coop::net::Session& s) {
    void* const c = g_machine.Get();
    MachineView v;
    if (!C::WriteGasAmount(c, 0.f) || !SetValve(c, true) || !ReadMachine(c, v) || !v.pouring) return Invalid("the join fixture did not write");
    MarkBase();
    DM::SendToSlot(s, 1, DM::Tag::kCrematorFuel, g_word);
    DM::SendToSlot(s, 1, DM::Tag::kCrematorFuel, kReady);
    Fact("the valve is open with no fuel and no can -- the first life's client is told");
    Go(HS::WaitLegs);
}

// The join arm, after the first life's legs: the next client is told what the machine holds once its world is whole.
void TellJoiner(coop::net::Session& s) {
    const bool here = s.HasPeerConn(1);
    switch (g_j) {
    case JS::WaitLeave:
        if (!here) g_j = JS::WaitPeer;
        return;
    case JS::WaitPeer: {
        if (!here || !MayStart(s)) return;
        MachineView v;
        if (!ReadMachine(g_machine.Get(), v)) return Invalid("the machine left the host's world");
        if (!v.pouring) return Invalid("the machine's valve was shut before the joiner was whole");
        DM::SendToSlot(s, 1, DM::Tag::kCrematorFuel, g_word);
        DM::SendToSlot(s, 1, DM::Tag::kCrematorFuel, DataWord(v.pouring, v.nozzle, v.gas));
        Fact("the joiner is whole in slot 1 -- told it the machine's valve is open (fuel %.1f)", v.gas);
        g_j = JS::WaitLeave;
        return;
    }
    }
}

}  // namespace

void HostTick(coop::net::Session& s) {
    if (g_h == HS::Done) {
        if (PeerEnded()) return EndedByPeer();
        if (CurrentArm() == Arm::Join && g_legsDone) return TellJoiner(s);
        return;
    }
    if (g_h != HS::Start && PeerEnded()) return EndedByPeer();
    switch (g_h) {
    case HS::Start:
        if (!MayStart(s)) return;
        switch (CurrentArm()) {
        case Arm::Valve:
            if (PickMachine()) StartValve(s);
            return;
        case Arm::Fill:
            if (PickMachine()) SpawnDockedCan();
            return;
        case Arm::Burn:
            if (PickMachine()) StartBurn(s);
            return;
        case Arm::Join:
            if (PickMachine()) StartJoin(s);
            return;
        case Arm::CanGate: {
            void* const me = coop::players::Registry::Get().Local();
            ue_wrap::FVector at{};
            if (!me || !E::TryGetActorLocation(me, at)) return;
            const ue_wrap::FVector fwd = E::GetActorForwardVector(me);
            g_can.Set(CD::SpawnProp(L"prop_gascan_C", ue_wrap::FVector{at.X + fwd.X * 150.f, at.Y + fwd.Y * 150.f, at.Z}, nullptr));
            if (!g_can.Get() || !GC::WriteAmount(g_can.Get(), kCanHeld)) return Invalid("the can did not spawn or its fuel did not write");
            Fact("spawned a gas can of %.1f beside the host's player", kCanHeld);
            Go(HS::WaitCan);
            return;
        }
        case Arm::Off:
            return;
        }
        return;
    case HS::WaitCan: {
        if (!CanEid()) return;
        const std::wstring key = ue_wrap::prop::GetKeyString(g_can.Get());
        if (key.empty() || key == L"None") {
            Late("the can never took a key", kBoundMs);
            return;
        }
        MarkBase();
        if (CurrentArm() == Arm::CanGate) {
            if (!coop::prop_save_data::Publish(&s, g_can.Get(), key)) return Invalid("the can's record was not published");
            g_republishBase = coop::prop_save_data::dev::RepublishedOwn();
            DM::SendToSlot(s, 1, DM::Tag::kCrematorFuel, g_canEid);
            Fact("can eid %u holds %.1f, its record published -- named to the client", g_canEid, kCanHeld);
            Go(HS::WaitForged);
            return;
        }
        DM::SendToSlot(s, 1, DM::Tag::kCrematorFuel, g_canEid);
        Fact("can eid %u -- named to the client", g_canEid);
        Go(HS::WaitSeen);
        return;
    }
    case HS::WaitSeen: {
        if (!PeerSaid(kCanSeen)) {
            Late("the client never saw the can", kBoundMs * 2);
            return;
        }
        void* const c = g_machine.Get();
        if (!c || !C::WriteGasAmount(c, kFillGas) || !SetValve(c, true))
            return Invalid("the machine's fuel and valve did not write");
        Fact("the valve is open, fuel written");
        Go(HS::Filling);
        return;
    }
    case HS::Filling:
        return JudgeFill(s);
    case HS::WaitBurn:
        return JudgeBurn(s);
    case HS::WaitPress:
        return JudgeValve(s);
    case HS::WaitForged:
        return JudgeGate(s);
    case HS::WaitLegs:
        if (PeerSaid(kLegsDone)) {
            g_legsDone = true;
            g_j = JS::WaitLeave;
            Go(HS::Done);
            Fact("the client's legs are done; the next client is told what the machine holds once it is whole");
            return;
        }
        Late("the client never finished its first life", kBoundMs * 2);
        return;
    case HS::Done:
        return;
    }
}

// A session end before the legs were done is a run that did not happen: the first step again. Legs that were done are kept for the
// joiner of the next life.
void HostOnDisconnect() {
    NewLife();
    if (g_legsDone || (g_h == HS::Done && CurrentArm() == Arm::Join)) return;
    g_h = HS::Start;
    g_machine.Reset();
    g_can.Reset();
    g_word = g_canEid = 0;
    g_burnPhase = 0;
    g_burnSaw = false;
}

}  // namespace coop::dev::cremator_fuel_drill::detail
