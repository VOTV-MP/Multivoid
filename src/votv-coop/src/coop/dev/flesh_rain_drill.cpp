// coop/dev/flesh_rain_drill.cpp -- see coop/dev/flesh_rain_drill.h.

#include "coop/dev/flesh_rain_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/shelter_spot.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/session/teleport_client.h"
#include "coop/world/flesh_rain_sync.h"

#include "ue_wrap/actors/prop_events.h"   // ReadIgnoreSave: the game's own ignoreSave, of any actor_save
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
#include <vector>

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

enum class Step : uint8_t { Arm, Far, Rain, Own, Join, Leave1, Leave2, Done };
Step g_step = Step::Arm;
uint64_t g_stepMs = 0;
uint64_t g_fromMs = 0;    // CLIENT: when the rain's word came
uint32_t g_cues = 0;      // CLIENT: the cues played before this session
void* g_rain = nullptr;   // HOST: the drill's rain; CLIENT 1: its own
coop::net::Session* g_session = nullptr;
uint32_t g_gone = 0;      // HOST: the slots that left, a bit each
bool g_joinedFar = false; // HOST: slot 2 first stood beyond a rain's reach of the host
std::string g_said;       // HOST: the legs' readings

void OnDeparted(int slot, const std::string&) { g_gone |= 1u << slot; }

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
    g_said += std::string(leg) + " clumps " + std::to_string(nearby) + " intros " + std::to_string(cues) + (ok ? "; " : " WRONG; ");
    if (!ok) HostEnds(RV::Outcome::Fail, g_said);
    return ok;
}

// HOST: every live rain asked through the game's own ignoreSave. A guest's must be left out of the save, at least one and at
// most `guests` of them; the drill's, which is the host's own, kept. False when the run has ended on it.
bool SaveMarks(const char* leg, int guests) {
    int others = 0, out = 0;
    bool own = false;
    for (void* r : FR::Live()) {
        bool ignored = false;
        if (!ue_wrap::prop::ReadIgnoreSave(r, ignored)) {
            HostEnds(RV::Outcome::Invalid, g_said + "the game's ignoreSave did not answer for a rain");
            return false;
        }
        if (r == g_rain) {
            own = !ignored;
        } else {
            ++others;
            out += ignored ? 1 : 0;
        }
    }
    if (others > guests) {
        HostEnds(RV::Outcome::Invalid, g_said + "a rain nobody here began fell");
        return false;
    }
    const bool ok = others > 0 && out == others && own;
    g_said += std::string(leg) + ": guests' rains " + std::to_string(others) + ", out of the save " + std::to_string(out) +
              ", the host's own " + (own ? "saved" : "NOT saved") + (ok ? "; " : " WRONG; ");
    if (!ok) HostEnds(RV::Outcome::Fail, g_said);
    return ok;
}

// The host to the floor beside the base's bed, far from the KPP gate where a guest of a fresh game appears.
bool HostToBed(void* body) {
    const coop::shelter_spot::Target bed = coop::shelter_spot::Choose(body);
    return bed.kind == coop::shelter_spot::Kind::Bed &&
           coop::teleport_client::ApplyLocally({bed.x, bed.y, bed.z, 0.f, 0.f, 0.f});
}

void HostTick(coop::net::Session* s) {
    if (InStep() > kBoundMs)
        return HostEnds(RV::Outcome::Invalid, g_said + "a wait ran out at step " + std::to_string(static_cast<int>(g_step)));
    void* const body = coop::players::Registry::Get().Local();
    FVector me{};
    if (!body || !E::TryGetActorLocation(body, me)) return;
    if (g_step > Step::Far && !LiveRain(g_rain))
        return HostEnds(RV::Outcome::Invalid, g_said + "the host's rain ended before the legs did");
    if (FVector at{}; g_step > Step::Far && !g_joinedFar && PuppetAt(2, at)) {
        if (Apart(at, me) < kReachCm)
            return HostEnds(RV::Outcome::Invalid, g_said + "slot 2 appeared within a rain's reach of the host");
        g_joinedFar = true;
    }
    switch (g_step) {
    case Step::Arm:
        if (!coop::host_world_settle::Settled() || !s->IsSlotWorldReady(1) || !DC::SeenHas(W("c1 ready"))) return;
        if (!SendFar(*s, me)) return HostEnds(RV::Outcome::Invalid, "slot 1 could not be sent 400 m off");
        Next(Step::Far);
        return;
    case Step::Far: {
        FVector at{};
        if (!PuppetAt(1, at) || Apart(at, me) < 2.f * kReachCm) return;
        if (s->IsSlotWorldReady(2)) return HostEnds(RV::Outcome::Invalid, "slot 2 joined before the rain");
        g_rain = FR::Begin();
        if (!g_rain || !FR::SetLeft(g_rain, kClumps) || !FR::Finish(g_rain))
            return HostEnds(RV::Outcome::Invalid, "no rain could be begun");
        UE_LOGI("%shost: a rain begun, slot 1 %.0f m off", kHead, Apart(at, me) / 100.f);
        if (!SaveMarks("at the rain's begin", 1)) return;
        if (!HostToBed(body)) return HostEnds(RV::Outcome::Invalid, g_said + "the host could not be put at the base's bed");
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
        g_said += "slot 1's own rain " + std::string(rest == "0" ? "refused; " : "fell WRONG; ");
        if (rest != "0") return HostEnds(RV::Outcome::Fail, g_said);
        Next(Step::Join);
        return;
    }
    case Step::Join:
        if (!Judge("c2 join=", "slot 2")) return;
        if (!g_joinedFar) return HostEnds(RV::Outcome::Invalid, g_said + "slot 2 was never seen to appear");
        if (!SaveMarks("at the joiner's rain", 2)) return;
        DC::Say(W("host leave c1"));
        Next(Step::Leave1);
        return;
    case Step::Leave1:
        // Slot 1 first, so that the last leaver is the one whose rain still has clumps to drop.
        if (!(g_gone & (1u << 1))) return;
        if (FR::Live().size() < 2) return HostEnds(RV::Outcome::Invalid, g_said + "no guest's rain was left to end");
        DC::Say(W("host leave c2"));
        Next(Step::Leave2);
        return;
    case Step::Leave2: {
        if (!(g_gone & (1u << 2))) return;
        const std::vector<void*> rains = FR::Live();
        const bool alone = rains.size() == 1 && rains[0] == g_rain;
        g_said += "both guests left, rains live " + std::to_string(rains.size()) + (alone ? " (the host's own)" : " WRONG");
        HostEnds(alone ? RV::Outcome::Pass : RV::Outcome::Fail, g_said);
        return;
    }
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

void ClientTick(coop::net::Session& s, uint8_t me) {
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
        Next(Step::Leave1);
        return;
    case Step::Join:
        if (InStep() < kRainMs) return;
        Report("c2 join=");
        Next(Step::Leave2);
        return;
    case Step::Leave1:
    case Step::Leave2:
        if (!DC::SeenHas(W(g_step == Step::Leave1 ? "host leave c1" : "host leave c2"))) return;
        Next(Step::Done);
        coop::net_pump::LeaveToMainMenu(s, "flesh rain drill: the guest leaves");
        return;
    default:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (!On() || !s || !s->running() || g_step == Step::Done) return;
    g_session = s;
    if (!s->connected() && g_step != Step::Leave2) return;   // the host judges its last leg with no guest left
    if (!g_stepMs) {   // the first step's bound starts at the first connected tick
        g_stepMs = ::GetTickCount64();
        g_cues = coop::flesh_rain_sync::DevPlayed();
        coop::net_pump::SubscribeSlotDeparted(&OnDeparted);
    }
    if (s->role() == coop::net::Role::Host) HostTick(s);
    else ClientTick(*s, coop::players::Registry::Get().LocalPeerId());
}

void OnDisconnect() {
    if (!On()) return;
    // A host whose last guest left keeps its session, and its last leg is still to be judged.
    if (g_session && g_session->running() && g_session->role() == coop::net::Role::Host) return;
    Next(Step::Arm);
    g_stepMs = 0;
    g_rain = nullptr;
    g_gone = 0;
    g_joinedFar = false;
    g_said.clear();
}

}  // namespace coop::dev::flesh_rain_drill
