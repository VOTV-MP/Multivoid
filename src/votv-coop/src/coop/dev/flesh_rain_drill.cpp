// coop/dev/flesh_rain_drill.cpp -- see coop/dev/flesh_rain_drill.h.

#include "coop/dev/flesh_rain_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/teleport_client.h"
#include "coop/world/flesh_rain_sync.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/flesh_rain.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

namespace coop::dev::flesh_rain_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace FR = ue_wrap::flesh_rain;
namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;
using ue_wrap::FVector;

constexpr const char* kVerdict = "flesh_rain";
constexpr const char* kHead    = "[RAIN-DRILL] ";
constexpr float kFarCm     = 40000.f;   // slot 1's distance from the host, past twice a rain's reach
constexpr float kReachCm   = 15000.f;   // a rain's reach
constexpr int32_t kClumps  = 1500;      // the drill's rain, 300 s of it, so slot 2 joins during it
constexpr int kEnough      = 10;        // clumps in the air about a player: five are born a second and fall 100 m
constexpr uint64_t kRainMs = 30000;     // from the rain's word, or slot 2's ready edge, to the reads: the intro is 10 s
constexpr uint64_t kOwnMs  = 2000;      // from a client's own rain to its read
constexpr uint64_t kBoundMs = 280000;   // any wait (slot 2's join is the longest); past it, INVALID

bool On() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::flesh_rain_drill) == "run";
    return on;
}

enum class Step : uint8_t { Arm, Far, Rain, Own, Join, Done };
Step g_step = Step::Arm;
uint64_t g_stepMs = 0;
uint64_t g_fromMs = 0;    // CLIENT: when the rain's word came
uint32_t g_cues = 0;      // CLIENT: the cues played before this session
void* g_rain = nullptr;   // HOST: the drill's rain; CLIENT 1: its own
bool g_ok = true;         // HOST: every leg so far held
std::string g_said;       // HOST: the legs' readings

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); g_fromMs = 0; }
uint64_t InStep() { return ::GetTickCount64() - g_stepMs; }
std::string W(const char* s) { return std::string(kHead) + s; }
bool LiveRain(void* rain) {
    for (void* r : FR::Live())
        if (r == rain) return true;
    return false;
}

void HostEnds(RV::Outcome o, const std::string& why) {
    UE_LOGI("%shost: %s", kHead, why.c_str());
    RV::Say(kVerdict, o, "%s", why.c_str());
    if (g_rain && LiveRain(g_rain)) FR::SetLeft(g_rain, 0);
    Next(Step::Done);
}

// Slot 1 to the ground kFarCm off the host, traced from 150 m above it: the host's height there can be in a hill.
bool SendFar(coop::net::Session& s, const FVector& me) {
    static const uint8_t kStatic[] = {0};
    ue_wrap::trace::Hit hit{};
    const float x = me.X + kFarCm;
    if (!ue_wrap::trace::LineHitForObjects(coop::players::Registry::Get().Local(), FVector{x, me.Y, me.Z + 15000.f},
                                           FVector{x, me.Y, me.Z - 100000.f}, kStatic, 1, nullptr, 0, &hit) || !hit.blocked)
        return false;
    return coop::teleport_client::OrderToPose(s, 1, FVector{x, me.Y, hit.point.Z + 200.f}, ue_wrap::FRotator{});
}

bool PuppetAt(uint8_t slot, FVector& at) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
    return rp && rp->valid() && rp->HasPose() && E::TryGetActorLocation(rp->GetActor(), at);
}

float Apart(const FVector& a, const FVector& b) { return std::hypot(a.X - b.X, a.Y - b.Y); }

// HOST: a player's "<clumps near> <cues played>".
bool Judge(const char* line, const char* leg) {
    std::string rest;
    if (!DC::SeenRestOf(W(line), &rest)) return false;
    int nearby = -1, cues = -1;
    if (std::sscanf(rest.c_str(), "%d %d", &nearby, &cues) != 2) {
        HostEnds(RV::Outcome::Invalid, g_said + leg + " said '" + rest + "'");
        return false;
    }
    const bool ok = nearby >= kEnough && cues == 1;
    g_ok = g_ok && ok;
    g_said += std::string(leg) + " clumps " + std::to_string(nearby) + " intros " + std::to_string(cues) + (ok ? "; " : " WRONG; ");
    return true;
}

void HostTick(coop::net::Session* s) {
    if (InStep() > kBoundMs)
        return HostEnds(RV::Outcome::Invalid, g_said + "a wait ran out at step " + std::to_string(static_cast<int>(g_step)));
    void* const body = coop::players::Registry::Get().Local();
    FVector me{};
    if (!body || !E::TryGetActorLocation(body, me)) return;
    if (g_step > Step::Far && !LiveRain(g_rain))
        return HostEnds(RV::Outcome::Invalid, g_said + "the host's rain ended before the legs did");
    switch (g_step) {
    case Step::Arm:
        if (!coop::host_world_settle::Settled() || !s->IsSlotWorldReady(1) || !DC::SeenHas(W("c1 ready"))) return;
        if (!SendFar(*s, me)) return HostEnds(RV::Outcome::Invalid, "slot 1 could not be sent 400 m off");
        Next(Step::Far);
        return;
    case Step::Far: {
        FVector at{};
        if (!PuppetAt(1, at) || Apart(at, me) < 2.f * kReachCm) return;
        g_rain = FR::Begin();
        if (!g_rain || !FR::SetLeft(g_rain, kClumps) || !FR::Finish(g_rain))
            return HostEnds(RV::Outcome::Invalid, "no rain could be begun");
        UE_LOGI("%shost: a rain begun, slot 1 %.0f m off", kHead, Apart(at, me) / 100.f);
        DC::Say(W("host rains"));
        Next(Step::Rain);
        return;
    }
    case Step::Rain:
        if (Judge("c1 far=", "slot 1")) Next(Step::Own);
        return;
    case Step::Own: {
        std::string rest;
        if (!DC::SeenRestOf(W("c1 own="), &rest)) return;
        if (rest != "0" && rest != "1") return HostEnds(RV::Outcome::Invalid, g_said + "slot 1 could begin no rain of its own");
        g_ok = g_ok && rest == "0";
        g_said += "slot 1's own rain " + std::string(rest == "0" ? "refused; " : "fell WRONG; ");
        Next(Step::Join);
        return;
    }
    case Step::Join:
        if (Judge("c2 join=", "slot 2")) HostEnds(g_ok ? RV::Outcome::Pass : RV::Outcome::Fail, g_said);
        return;
    default:
        return;
    }
}

// This player's reading: the clumps within a rain's reach of it, and the intros played since the session began.
void Report(const char* line) {
    void* const body = coop::players::Registry::Get().Local();
    FVector me{}, at{};
    if (!body || !E::TryGetActorLocation(body, me)) return DC::Say(W(line) + "no body");
    int n = 0;
    for (void* o : R::FindObjectsByClass(L"prop_garbageClump_C")) {
        if (!o || !R::IsLive(o) || R::NameStartsWith(R::NameOf(o), L"Default__") || !E::TryGetActorLocation(o, at)) continue;
        if ((at.X - me.X) * (at.X - me.X) + (at.Y - me.Y) * (at.Y - me.Y) < kReachCm * kReachCm) ++n;
    }
    DC::Say(W(line) + std::to_string(n) + " " + std::to_string(coop::flesh_rain_sync::DevPlayed() - g_cues));
}

void ClientTick(uint8_t me) {
    switch (g_step) {
    case Step::Arm:
        if (!coop::net_pump::HasAnnouncedWorldReady()) return;
        if (me == 1) DC::Say(W("c1 ready"));
        Next(me == 1 ? Step::Rain : me == 2 ? Step::Join : Step::Done);
        return;
    case Step::Rain:
        if (!g_fromMs) {
            if (DC::SeenHas(W("host rains"))) g_fromMs = ::GetTickCount64();
            return;
        }
        if (::GetTickCount64() - g_fromMs < kRainMs) return;
        Report("c1 far=");
        // A rain as this client's own day cycle would begin it: the lane must end it.
        g_rain = FR::Begin();
        if (g_rain) FR::Finish(g_rain);
        Next(Step::Own);
        return;
    case Step::Own:
        if (InStep() < kOwnMs) return;
        DC::Say(W("c1 own=") + (g_rain ? (LiveRain(g_rain) ? "1" : "0") : "none"));
        Next(Step::Done);
        return;
    case Step::Join:
        if (InStep() < kRainMs) return;
        Report("c2 join=");
        Next(Step::Done);
        return;
    default:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (!On() || !s || !s->running() || !s->connected() || g_step == Step::Done) return;
    if (!g_stepMs) {   // the first step's bound starts at the first connected tick
        g_stepMs = ::GetTickCount64();
        g_cues = coop::flesh_rain_sync::DevPlayed();
    }
    if (s->role() == coop::net::Role::Host) HostTick(s);
    else ClientTick(coop::players::Registry::Get().LocalPeerId());
}

void OnDisconnect() {
    if (!On()) return;
    Next(Step::Arm);
    g_stepMs = 0;
    g_rain = nullptr;
    g_ok = true;
    g_said.clear();
}

}  // namespace coop::dev::flesh_rain_drill
