// coop/dev/lightning_drill.cpp -- see coop/dev/lightning_drill.h.

#include "coop/dev/lightning_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cstdint>
#include <cstdlib>
#include <string>
#include <unordered_set>

namespace coop::dev::lightning_drill {
namespace {

namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;

constexpr const char* kVerdict = "lightning";
constexpr const char* kHead    = "[LIGHTNING-DRILL] ";
constexpr int kBolts           = 3;
constexpr uint64_t kGapMs      = 3000;     // between the analyzers
constexpr uint64_t kStrikeMs   = 20000;    // after the last analyzer, the longest wait for the strikes
constexpr uint32_t kSettle     = 120;      // ticks from the host's end word to the client's read
constexpr uint64_t kBoundMs    = 240000;   // any wait; past it the run says INVALID

bool On() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::lightning_drill) == "run";
    return on;
}

enum class Step : uint8_t { Arm, Fire, Await, Done };
Step g_step = Step::Arm;
uint64_t g_stepMs = 0;
uint32_t g_ticks = 0;
int g_fired = 0;                   // HOST: the analyzers spawned
uint32_t g_seen = 0;               // the strikes that appeared in this world
std::unordered_set<void*> g_alive; // the strikes alive at the last tick

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); g_ticks = 0; }
bool Expired() { return g_stepMs && ::GetTickCount64() - g_stepMs > kBoundMs; }

// A strike alive now and not at the last tick is a new one (a strike lives 10 s; the bolts are 3 s apart).
void CountStrikes() {
    std::unordered_set<void*> now;
    for (void* o : R::FindObjectsByClass(L"lightningStrike_C")) {
        if (!o || !R::IsLive(o) || R::NameStartsWith(R::NameOf(o), L"Default__")) continue;
        now.insert(o);
        if (!g_alive.count(o)) ++g_seen;
    }
    g_alive.swap(now);
}

// Its strike certain: the analyzer rolls `chance` once its height search ends.
void SureStrike(void* /*ctx*/, void* analyzer) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(analyzer), L"chance");
    if (off >= 0) *reinterpret_cast<float*>(static_cast<uint8_t*>(analyzer) + off) = 1.f;
}

// A height analyzer 5 m over the host's player, the one the weather and the angry church spawn: its own tick spawns
// the strike from bytecode, never through ProcessEvent.
bool AnalyzerBolt() {
    ue_wrap::FVector h{};
    if (!E::TryGetActorLocation(coop::players::Registry::Get().Local(), h)) return false;
    return ue_wrap::item_spawn::Spawn(L"lightningHeightAnalyzer_C", ue_wrap::FVector{h.X, h.Y, h.Z + 500.f}, &SureStrike) !=
           nullptr;
}

void HostEnds(RV::Outcome o, const std::string& why) {
    UE_LOGI("%shost: %s", kHead, why.c_str());
    RV::Say(kVerdict, o, "%s", why.c_str());
    Next(Step::Done);
}

void HostTick(coop::net::Session* s) {
    CountStrikes();
    switch (g_step) {
    case Step::Arm:
        if (!coop::host_world_settle::Settled() || !s->IsSlotWorldReady(1) || !DC::SeenHas(std::string(kHead) + "c1 ready")) {
            if (Expired()) HostEnds(RV::Outcome::Invalid, "slot 1 never got ready");
            return;
        }
        g_seen = 0;
        Next(Step::Fire);
        g_stepMs -= kGapMs;   // the first bolt at once
        return;
    case Step::Fire:
        if (::GetTickCount64() - g_stepMs < kGapMs) return;
        if (g_fired < kBolts) {
            if (!AnalyzerBolt()) return HostEnds(RV::Outcome::Invalid, "the height analyzer did not spawn");
            UE_LOGI("%shost: height analyzer %d", kHead, ++g_fired);
            Next(Step::Fire);
            return;
        }
        if (g_seen < static_cast<uint32_t>(kBolts) && ::GetTickCount64() - g_stepMs < kStrikeMs) return;
        if (g_seen == 0) return HostEnds(RV::Outcome::Invalid, "the analyzers spawned no strike on the host");
        DC::Say(std::string(kHead) + "host end");
        Next(Step::Await);
        return;
    case Step::Await: {
        std::string rest;
        if (DC::SeenRestOf(std::string(kHead) + "c1 strikes=", &rest)) {
            const unsigned long got = std::strtoul(rest.c_str(), nullptr, 10);
            return HostEnds(got >= g_seen ? RV::Outcome::Pass : RV::Outcome::Fail,
                            "slot 1 saw " + std::to_string(got) + " of the host's " + std::to_string(g_seen) + " strikes");
        }
        if (Expired()) HostEnds(RV::Outcome::Invalid, "the client never reported");
        return;
    }
    default:
        return;
    }
}

void ClientTick(uint8_t me) {
    if (me != 1) return;
    CountStrikes();
    if (g_step == Step::Arm) {
        if (!coop::net_pump::HasAnnouncedWorldReady()) return;
        g_seen = 0;
        DC::Say(std::string(kHead) + "c1 ready");
        Next(Step::Await);
        return;
    }
    if (g_step != Step::Await || !DC::SeenHas(std::string(kHead) + "host end") || ++g_ticks < kSettle) return;
    UE_LOGI("%sclient: %u strikes", kHead, g_seen);
    DC::Say(std::string(kHead) + "c1 strikes=" + std::to_string(g_seen));
    Next(Step::Done);
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (!On() || !s || !s->running() || !s->connected() || g_step == Step::Done) return;
    if (!g_stepMs) g_stepMs = ::GetTickCount64();   // the first step's bound starts at the first connected tick
    if (s->role() == coop::net::Role::Host) HostTick(s);
    else ClientTick(coop::players::Registry::Get().LocalPeerId());
}

void OnDisconnect() {
    g_alive.clear();
    if (g_step == Step::Done) return;
    g_step = Step::Arm;
    g_stepMs = 0;
    g_ticks = 0;
    g_fired = 0;
    g_seen = 0;
}

}  // namespace coop::dev::lightning_drill
