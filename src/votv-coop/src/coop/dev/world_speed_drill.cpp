// coop/dev/world_speed_drill.cpp -- see coop/dev/world_speed_drill.h.

#include "coop/dev/world_speed_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/actors/sleep.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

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
namespace V   = ue_wrap::vitals;
namespace SLP = ue_wrap::sleep;
namespace DC  = coop::dev::drill_chat;
namespace RV  = coop::rig_verdict;

constexpr const char* kVerdict = "worldspeed";
constexpr const char* kHead    = "[WSPEED-DRILL] ";
constexpr uint32_t kSettle     = 180;      // ticks a speed must have stood, or had to cross
constexpr uint64_t kBoundMs    = 300000;   // any wait (slot 2's join is the longest); past it, INVALID
constexpr float kSame          = 0.011f;   // two speeds are one within this
constexpr float kHoldNeed      = 50.f;     // a sleep need the game neither wakes at nor aborts on
constexpr float kWakeNeed      = 100.f;    // the need the game's own poll wakes at

bool On() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::world_speed_drill) == "run";
    return on;
}

enum class Step : uint8_t { Arm, Turn, Press, Rest, Join, Bed, Woke, Done };
Step g_step = Step::Arm;
uint64_t g_stepMs = 0;
uint32_t g_ticks = 0;
float g_last = 0.f;     // the speed at the last tick
float g_clock = 0.f;    // HOST: the speed the clock left the world at
bool g_asleep = false;  // this peer's staged sleep began
bool g_dreams = false;  // this peer's nightmare chance is held at 0
bool g_ok = true;       // HOST: every leg so far held
std::string g_said;     // HOST: the legs' readings

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); g_ticks = 0; g_asleep = false; }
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

// A clock laid by the player and pressed as its hand would (playerHandUse_RMB).
bool PressClock() {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!me || !E::TryGetActorLocation(me, at)) return false;
    at.X += 100.f;
    void* const clock = ue_wrap::item_spawn::Spawn(L"prop_timeclock_C", at);
    if (!clock) return false;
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
        g_ticks = 0;
        UE_LOGI("%sasleep at speed %.3f", kHead, SLP::GetGlobalTimeDilation());
        return 0;
    }
    if (SLP::IsSleeping()) {
        V::Write(V::Field::Sleep, ++g_ticks < kSettle ? kHoldNeed : kWakeNeed);
        return 0;
    }
    ReleaseDreams();
    UE_LOGI("%sawake at speed %.3f", kHead, SLP::GetGlobalTimeDilation());
    return 1;
}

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
        static const char* const kWaits[] = {"slot 1", "the clock's timeline", "slot 1's reading", "slot 1's rest",
                                             "slot 2", "the host's own sleep", "slot 1's last reading", ""};
        return HostEnds(RV::Outcome::Invalid, g_said + "waited too long for " + kWaits[static_cast<int>(g_step)]);
    }
    const float v = SLP::GetGlobalTimeDilation();
    switch (g_step) {
    case Step::Arm:
        if (!coop::host_world_settle::Settled() || !s->IsSlotWorldReady(1) || !DC::SeenHas(W("c1 ready"))) return;
        if (std::fabs(v - 1.f) > kSame) return HostEnds(RV::Outcome::Invalid, "the host's world does not start at speed 1");
        if (!PressClock()) return HostEnds(RV::Outcome::Invalid, "no clock could be laid and pressed on the host");
        g_last = v;
        Next(Step::Turn);
        return;
    case Step::Turn:
        if (v != g_last) g_ticks = 0;
        g_last = v;
        if (std::fabs(v - 1.f) < 0.05f || ++g_ticks < kSettle) return;
        g_clock = v;
        DC::Say(W("host pressed"));
        Next(Step::Press);
        return;
    case Step::Press:
        if (Read("c1 press=", "press", g_clock)) Next(Step::Rest);
        return;
    case Step::Rest:
        if (DC::SeenHas(W("c1 refused"))) return HostEnds(RV::Outcome::Invalid, g_said + "slot 1's sleep was refused");
        if (Read("c1 rest=", "rest", g_clock)) Next(Step::Join);
        return;
    case Step::Join:
        if (Read("c2 join=", "join", g_clock)) Next(Step::Bed);
        return;
    case Step::Bed: {
        const int n = Nap();
        if (n < 0) return HostEnds(RV::Outcome::Invalid, g_said + "the host's sleep was refused");
        if (n == 0) return;
        DC::Say(W("host woke"));
        Next(Step::Woke);
        return;
    }
    case Step::Woke:
        if (std::fabs(v - g_clock) <= kSame)
            return HostEnds(RV::Outcome::Invalid, g_said + "the host's wake left the clock's speed standing");
        if (Read("c1 woke=", "hostwake", v)) HostEnds(g_ok ? RV::Outcome::Pass : RV::Outcome::Fail, g_said);
        return;
    default:
        return;
    }
}

void Report(const char* line) { DC::Say(W(line) + F(SLP::GetGlobalTimeDilation())); }

void ClientTick(uint8_t me) {
    switch (g_step) {
    case Step::Arm:
        if (!coop::net_pump::HasAnnouncedWorldReady()) return;
        if (me == 1) DC::Say(W("c1 ready"));
        Next(me == 1 ? Step::Press : me == 2 ? Step::Join : Step::Done);
        return;
    case Step::Press:
        if (!DC::SeenHas(W("host pressed")) || ++g_ticks < kSettle) return;
        Report("c1 press=");
        Next(Step::Rest);
        return;
    case Step::Rest: {
        const int n = Nap();
        if (n == 0) return;
        if (n < 0) DC::Say(W("c1 refused"));
        else Report("c1 rest=");
        Next(n < 0 ? Step::Done : Step::Woke);
        return;
    }
    case Step::Join:
        if (++g_ticks < kSettle) return;
        Report("c2 join=");
        Next(Step::Done);
        return;
    case Step::Woke:
        if (!DC::SeenHas(W("host woke")) || ++g_ticks < kSettle) return;
        Report("c1 woke=");
        Next(Step::Done);
        return;
    default:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (!On() || !s || !s->running() || !s->connected() || g_step == Step::Done || !SLP::EnsureResolved()) return;
    if (!g_stepMs) g_stepMs = ::GetTickCount64();   // the first step's bound starts at the first connected tick
    if (s->role() == coop::net::Role::Host) HostTick(s);
    else ClientTick(coop::players::Registry::Get().LocalPeerId());
}

void OnDisconnect() {
    if (!On()) return;
    ReleaseDreams();
    Next(Step::Arm);
    g_stepMs = 0;
    g_ok = true;
    g_said.clear();
}

}  // namespace coop::dev::world_speed_drill
