// coop/dev/custompic_measure.cpp -- see coop/dev/custompic_measure.h. The arm and the tick: once the host's world has settled, M1
// (custompic_measure_sources.cpp, with its raw leg custompic_measure_raw.cpp) runs a tick at a time, then M3
// (custompic_measure_apply.cpp), then the raw-texture search (custompic_measure_rawtex.cpp), then the done line.
//
// Pacing: each leg is a state machine that does one step per drill tick (one per game frame) and says when it is over; nothing
// counts a clock but the apply leg's bound on a spawned poster's material appearing. The drill judges nothing.

#include "coop/dev/custompic_measure.h"

#include "custompic_measure_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"

namespace coop::dev::custompic_measure {

namespace detail {

void Skipped(const char* step, const char* why) { Fact(step, "skipped (%s)", why); }

}  // namespace detail

namespace {

namespace D = detail;
namespace E = ue_wrap::engine;

enum class St : uint8_t { WaitWorld, Capture, Apply, RawTex, Done };

St g_st = St::WaitWorld;
bool g_off = false;           // a client, or the drill finished: nothing more to do
D::Capture g_s1024;           // M1's 1024 px capture, which M3 decodes

bool On() {
    static const bool s = coop::config::ResolveEnum(::coop::config_registry::rows::content_drill) == "custompic";
    return s;
}

void* WorldReady() {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    return me && coop::host_world_settle::Settled() && E::TryGetActorLocation(me, at) ? me : nullptr;
}

void Finish() {
    D::Fact("cp.done", "yes");
    UE_LOGI("rig: VERDICT custompic DONE -- measured, nothing judged");
    g_st = St::Done;
    g_off = true;
}

void Step() {
    switch (g_st) {
    case St::WaitWorld:
        if (WorldReady()) {
            D::Note("the world is settled: M1 starts");
            g_st = St::Capture;
        }
        return;
    case St::Capture:
        if (void* const world = WorldReady()) {
            if (D::StepCapture(world, g_s1024) > 0) g_st = St::Apply;
        }
        return;
    case St::Apply:
        if (void* const world = WorldReady()) {
            if (D::StepApply(world, g_s1024) > 0) g_st = St::RawTex;
        }
        return;
    case St::RawTex:
        D::ReportRawTexture();
        Finish();
        return;
    case St::Done:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (g_off || !On()) return;
    if (session && session->running() && session->role() == coop::net::Role::Client) {
        D::Note("host only: this peer is a client, so it measures nothing");
        g_off = true;
        return;
    }
    Step();
}

}  // namespace coop::dev::custompic_measure
