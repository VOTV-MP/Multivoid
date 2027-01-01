// coop/dev/world_speed_drill.cpp -- see coop/dev/world_speed_drill.h.
//
// The host acts and then sends its marker (coop/dev/drill_marker) on the stream the speed took, so a client reads on the
// tick the marker is there and the reading is final. A wrong reading says FAIL at once; a bound says only INVALID.

#include "coop/dev/world_speed_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/world_speed_sync.h"

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/actors/sleep.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace coop::dev::world_speed_drill {
namespace {

namespace R   = ue_wrap::reflection;
namespace E   = ue_wrap::engine;
namespace EL  = coop::element;
namespace V   = ue_wrap::vitals;
namespace SLP = ue_wrap::sleep;
namespace DC  = coop::dev::drill_chat;
namespace DM  = coop::dev::drill_marker;
namespace RV  = coop::rig_verdict;

constexpr const char* kVerdict = "worldspeed";
constexpr const char* kHead    = "[WSPEED-DRILL] ";
constexpr const wchar_t* kClock = L"prop_timeclock_C";
constexpr uint64_t kBoundMs    = 300000;   // any wait (slot 2's join is the longest); past it, INVALID
constexpr float kSame          = 0.011f;   // two speeds are one within this
constexpr float kHoldNeed      = 50.f;     // a sleep need the game neither wakes at nor aborts on
constexpr float kWakeNeed      = 100.f;    // the need the game's own poll wakes at

// The words of the host's markers.
constexpr uint8_t kLaid = 1, kPressed = 2, kRestNow = 3, kWoke = 4, kJoined = 5;

// run: the host presses the clock. client: slot 1 takes the clock the host laid and presses it.
enum class Arm { Off, Run, Client };
Arm ArmOf() {
    static const Arm a = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::world_speed_drill);
        return v == "run" ? Arm::Run : v == "client" ? Arm::Client : Arm::Off;
    }();
    return a;
}

// The host runs Arm, Lay, Turn, Press, Rest, Join, Bed, Woke; slot 1 runs Arm, Lay, Take, Press, Rest, Woke; slot 2 Join.
enum class Step : uint8_t { Arm, Lay, Take, Turn, Press, Rest, Join, Bed, Woke, Done };
Step g_step = Step::Arm;
uint64_t g_stepMs = 0;
void* g_laid = nullptr;     // HOST: the clock laid for slot 1
uint32_t g_ends = 0;        // HOST: the clock timeline ends counted before the press
float g_clock = 0.f;        // HOST: the speed the clock left the world at
float g_woken = 0.f;        // HOST: the speed its own wake left
bool g_askedJoin = false;   // HOST: slot 2 has its marker
bool g_asleep = false;      // this peer's staged sleep began
bool g_dreams = false;      // this peer's nightmare chance is held at 0
bool g_ok = true;           // HOST: every leg so far held
std::string g_said;         // HOST: the legs' readings

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); g_asleep = false; }
bool Expired() { return g_stepMs && ::GetTickCount64() - g_stepMs > kBoundMs; }
std::string W(const char* s) { return std::string(kHead) + s; }
std::string F(float v) {
    char b[24];
    std::snprintf(b, sizeof(b), "%.3f", v);
    return b;
}

void ReleaseDreams() {
    if (g_dreams) SLP::SetDreamProbability(-1.f);
    g_dreams = false;
}

void HostEnds(RV::Outcome o, const std::string& why) {
    ReleaseDreams();
    UE_LOGI("%shost: %s", kHead, why.c_str());
    RV::Say(kVerdict, o, "%s", why.c_str());
    Next(Step::Done);
}

// HOST: a clock laid beside `slot`'s player, or beside its own with no such puppet.
void* LayClock(uint8_t slot) {
    coop::RemotePlayer* const puppet = coop::players::Registry::Get().Puppet(slot);
    void* const beside = puppet && puppet->GetActor() ? puppet->GetActor() : coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!beside || !E::TryGetActorLocation(beside, at)) return nullptr;
    at.X += 100.f;
    return ue_wrap::item_spawn::Spawn(kClock, at);
}

// A clock pressed as its holder's hand would (playerHandUse_RMB).
bool Press(void* clock) {
    void* const me = coop::players::Registry::Get().Local();
    if (!me || !clock) return false;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(clock), L"playerHandUse_RMB"));
    return f.valid() && f.Set<void*>(L"player", me) && ue_wrap::Call(clock, f);
}

// One sleep and its wake by the game's own calls. 1 once awake again, 0 while it runs, -1 refused.
int Nap() {
    if (!g_asleep) {
        V::Write(V::Field::Sleep, kHoldNeed);
        g_dreams = SLP::SetDreamProbability(0.f);
        void* const bed = SLP::FindBed();
        if (!bed || !SLP::CallSleep(bed) || !SLP::IsSleeping()) return -1;
        g_asleep = true;
        UE_LOGI("%sasleep at speed %.3f", kHead, SLP::GetGlobalTimeDilation());
        return 0;
    }
    if (SLP::IsSleeping()) {
        V::Write(V::Field::Sleep, kWakeNeed);
        return 0;
    }
    ReleaseDreams();
    UE_LOGI("%sawake at speed %.3f", kHead, SLP::GetGlobalTimeDilation());
    return 1;
}

bool Mark(coop::net::Session& s, uint8_t word, uint32_t value = 0) {
    return DM::Send(s, DM::Tag::kWorldSpeed, DM::WordToken(word, value));
}
bool Marked(uint8_t word, uint32_t& value) { return DM::FindWord(DM::Tag::kWorldSpeed, word, value); }
void NoMarker() { HostEnds(RV::Outcome::Invalid, g_said + "the host's marker did not go out"); }

// HOST: a peer's reading against `want`. False while it has not come.
bool Read(const char* line, const char* leg, float want) {
    std::string rest;
    if (!DC::SeenRestOf(W(line), &rest)) return false;
    const float got = static_cast<float>(std::atof(rest.c_str()));
    const bool ok = got > 0.f && std::fabs(got - want) <= kSame;
    g_ok = g_ok && ok;
    g_said += std::string(leg) + " " + rest + "/" + F(want) + (ok ? "; " : " WRONG; ");
    return true;
}

void HostTick(coop::net::Session* s) {
    if (Expired()) {
        static const char* const kWaits[] = {"slot 1", "the laid clock's element", "", "the clock's timeline", "slot 1's reading",
                                             "slot 1's rest", "slot 2", "the host's own sleep", "slot 1's last reading", ""};
        return HostEnds(RV::Outcome::Invalid, g_said + "waited too long for " + kWaits[static_cast<int>(g_step)]);
    }
    const float v = SLP::GetGlobalTimeDilation();
    switch (g_step) {
    case Step::Arm:
        if (!coop::host_world_settle::Settled() || !s->IsSlotWorldReady(1) || !DC::SeenHas(W("c1 ready"))) return;
        if (std::fabs(v - 1.f) > kSame) return HostEnds(RV::Outcome::Invalid, "the host's world does not start at speed 1");
        g_ends = coop::world_speed_sync::ClockEnds();
        if (ArmOf() == Arm::Client) {
            g_laid = LayClock(1);
            if (!g_laid) return HostEnds(RV::Outcome::Invalid, "no clock could be laid for slot 1");
            Next(Step::Lay);
            return;
        }
        if (!Press(LayClock(0))) return HostEnds(RV::Outcome::Invalid, "no clock could be laid and pressed on the host");
        Next(Step::Turn);
        return;
    case Step::Lay: {
        const EL::ElementId eid = EL::Registry::Get().EidForActor(g_laid);
        if (eid == EL::kInvalidId) return;
        if (!Mark(*s, kLaid, eid)) return NoMarker();
        Next(Step::Turn);
        return;
    }
    case Step::Turn:
        if (DC::SeenHas(W("c1 invalid"))) return HostEnds(RV::Outcome::Invalid, "slot 1 could not take and press the clock");
        if (coop::world_speed_sync::ClockEnds() == g_ends) return;
        if (std::fabs(v - 1.f) < 0.05f) return HostEnds(RV::Outcome::Invalid, "the clock's turn left the speed at 1");
        if (s->IsSlotConnected(2)) return HostEnds(RV::Outcome::Invalid, "slot 2 was in before the clock's turn ended");
        g_clock = v;
        if (!Mark(*s, kPressed)) return NoMarker();
        Next(Step::Press);
        return;
    case Step::Press:
        if (!Read("c1 press=", "press", g_clock)) return;
        if (!g_ok) return HostEnds(RV::Outcome::Fail, g_said);
        if (!Mark(*s, kRestNow)) return NoMarker();
        Next(Step::Rest);
        return;
    case Step::Rest:
        if (DC::SeenHas(W("c1 refused"))) return HostEnds(RV::Outcome::Invalid, g_said + "slot 1's sleep was refused");
        if (!Read("c1 rest=", "rest", g_clock)) return;
        if (!g_ok) return HostEnds(RV::Outcome::Fail, g_said);
        Next(Step::Join);
        return;
    case Step::Join:
        // The joiner's world-ready answer has gone out by the time its slot reads world-ready, so the marker is behind it.
        if (!g_askedJoin) {
            if (!s->IsSlotWorldReady(2)) return;
            if (!DM::SendToSlot(*s, 2, DM::Tag::kWorldSpeed, DM::WordToken(kJoined))) return NoMarker();
            g_askedJoin = true;
            return;
        }
        if (!Read("c2 join=", "join", g_clock)) return;
        if (!g_ok) return HostEnds(RV::Outcome::Fail, g_said);
        Next(Step::Bed);
        return;
    case Step::Bed: {
        const int n = Nap();
        if (n < 0) return HostEnds(RV::Outcome::Invalid, g_said + "the host's sleep was refused");
        if (n == 0) return;
        g_woken = SLP::GetGlobalTimeDilation();
        if (std::fabs(g_woken - g_clock) <= kSame)
            return HostEnds(RV::Outcome::Invalid, g_said + "the host's wake left the clock's speed standing");
        if (!Mark(*s, kWoke)) return NoMarker();
        Next(Step::Woke);
        return;
    }
    case Step::Woke:
        if (Read("c1 woke=", "hostwake", g_woken)) HostEnds(g_ok ? RV::Outcome::Pass : RV::Outcome::Fail, g_said);
        return;
    default:
        return;
    }
}

void Report(const char* line) { DC::Say(W(line) + F(SLP::GetGlobalTimeDilation())); }

void CannotPress() {
    DC::Say(W("c1 invalid"));
    Next(Step::Done);
}

void ClientTick(uint8_t me) {
    uint32_t value = 0;
    switch (g_step) {
    case Step::Arm:
        if (!coop::net_pump::HasAnnouncedWorldReady()) return;
        if (me == 1) DC::Say(W("c1 ready"));
        Next(me == 2 ? Step::Join : me != 1 ? Step::Done : ArmOf() == Arm::Client ? Step::Lay : Step::Press);
        return;
    case Step::Lay: {   // the host's clock, once its mirror is here
        if (!Marked(kLaid, value)) return;
        const EL::Element* const laid = EL::Registry::Get().Get(value);
        void* const copy = laid ? laid->LiveActor() : nullptr;
        if (!copy) return;
        void* const body = coop::players::Registry::Get().Local();
        bool collected = false;
        if (!body || !E::CallMainPlayerHoldObject(body, copy, collected)) return CannotPress();
        Next(Step::Take);
        return;
    }
    case Step::Take:   // the take is the host's to grant; the press waits until the host has this peer's hand
        if (!coop::hand_item::OwnAnnounced(kClock)) return;
        if (!Press(coop::hand_item::LocalHandActor())) return CannotPress();
        Next(Step::Press);
        return;
    case Step::Press:
        if (!Marked(kPressed, value)) return;
        Report("c1 press=");
        Next(Step::Rest);
        return;
    case Step::Rest: {
        if (!Marked(kRestNow, value)) return;
        const int n = Nap();
        if (n == 0) return;
        if (n < 0) DC::Say(W("c1 refused"));
        else Report("c1 rest=");
        Next(n < 0 ? Step::Done : Step::Woke);
        return;
    }
    case Step::Join:
        if (!Marked(kJoined, value)) return;
        Report("c2 join=");
        Next(Step::Done);
        return;
    case Step::Woke:
        if (!Marked(kWoke, value)) return;
        Report("c1 woke=");
        Next(Step::Done);
        return;
    default:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (ArmOf() == Arm::Off || !s || !s->running() || !s->connected() || g_step == Step::Done || !SLP::EnsureResolved()) return;
    DM::Enable();
    if (!g_stepMs) g_stepMs = ::GetTickCount64();   // the first step's bound starts at the first connected tick
    if (s->role() == coop::net::Role::Host) HostTick(s);
    else ClientTick(coop::players::Registry::Get().LocalPeerId());
}

void OnDisconnect() {
    if (ArmOf() == Arm::Off) return;
    ReleaseDreams();
    Next(Step::Arm);
    g_stepMs = 0;
    g_laid = nullptr;
    g_askedJoin = false;
    g_ok = true;
    g_said.clear();
}

}  // namespace coop::dev::world_speed_drill
