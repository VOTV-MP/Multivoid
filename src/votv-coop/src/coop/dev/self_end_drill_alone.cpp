// coop/dev/self_end_drill_alone.cpp -- see coop/dev/self_end_drill.h: `alone`, a host with no guest, who plays the four
// legs as in single player: a flare thrown and a mine walked over blast once each, an impostor beside the host stands
// its judged tick and one past 52 m ends by it. No tick of an impostor is cancelled. The first FAIL ends the drill; a
// bound only says INVALID.

#include "self_end_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/session/host_world_settle.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <string>

namespace coop::dev::self_end_drill::detail {
namespace {

namespace E  = ue_wrap::engine;
namespace RV = coop::rig_verdict;

constexpr uint64_t kStepBoundMs = 90000;
constexpr uint64_t kWalkBoundMs = 240000;  // the host's world, and the mine's walk
constexpr float    kEveryS = 3.f;

enum class Solo : uint8_t { Flare, Mine, Seen, Unseen, Count };
enum class Step : uint8_t { World, Begin, Find, Act, Judge };

Solo        g_leg = Solo::Flare;
Step        g_step = Step::World;
const char* g_what = "the host's world";
uint64_t    g_since = 0;
ue_wrap::CachedObjRef g_laid;
std::string g_invalid;
FarSearch   g_search;
int         g_farM = 0;  // how far off the unseen impostor lay

const char* LegName(Solo leg) {
    static constexpr const char* kNames[] = {"alone flare", "alone mine", "alone impostor seen",
                                             "alone impostor unseen"};
    return kNames[static_cast<int>(leg)];
}

Kind KindOfLeg(Solo leg) {
    return leg == Solo::Flare ? Kind::Flare : leg == Solo::Mine ? Kind::Mine : Kind::Impostor;
}

void Go(Step step, const char* what) {
    g_step = step;
    g_what = what;
    g_since = ::GetTickCount64();
}

void Fail(const std::string& why) {
    GuardPut();
    Finish(RV::Outcome::Fail, std::string(LegName(g_leg)) + ": " + why);
}

void LegOver() {
    CancelAct();
    EmptyHand(KindOfLeg(g_leg));
    DestroyView();
    CloseView();
    HealthRestore();
    g_leg = static_cast<Solo>(static_cast<int>(g_leg) + 1);
    if (g_leg != Solo::Count) return Go(Step::Begin, "the leg's thing");
    GuardPut();
    if (!g_invalid.empty()) return Finish(RV::Outcome::Invalid, g_invalid);
    Finish(RV::Outcome::Pass, "alone flare, mine, impostor seen and impostor unseen (" + std::to_string(g_farM) +
                                  " m off) passed");
}

void Lacked(const std::string& what) {
    if (!g_invalid.empty()) g_invalid += "; ";
    g_invalid += std::string(LegName(g_leg)) + ": " + what;
    UE_LOGI("[SELF-END] host: leg %s: %s", LegName(g_leg), what.c_str());
    LegOver();
}

// The leg's impostor is on the floor: it ticks every 3 s and is judged.
void TickImpostor() {
    if (!g_laid.Get() || !SetTickEvery(g_laid.Get(), kEveryS)) return Lacked("no impostor with a tick of 3 s");
    Go(Step::Judge, "the impostor's judged tick");
}

// The far impostor's stand, searched a few candidates a tick, then the impostor on it.
void LayFar() {
    void* const me = Me();
    Vec at{}, spot{};
    if (!me || !E::TryGetActorLocation(me, at)) return;
    const Found found = FarPoint(g_search, me, at, kStandCm + kWalkGoalCm, nullptr, spot);
    if (found == Found::Searching) return;
    if (found == Found::No) return Lacked(Refused(g_search));
    g_farM = static_cast<int>(Dist(at, spot) / 100.f);
    g_laid.Set(LayThing(Kind::Impostor, spot));
    HoldTick(g_laid.Get());
    TickImpostor();
}

void BeginLeg() {
    g_laid.Reset();
    HealthSave();
    BeginView(KindOfLeg(g_leg));
    UE_LOGI("[SELF-END] host: leg %s begins", LegName(g_leg));
    switch (g_leg) {
    case Solo::Flare:
        StartAct(Act::ThrowFlare, nullptr, nullptr);
        return Go(Step::Act, "the throw");
    case Solo::Mine:
        g_laid.Set(LayAhead(Me(), Kind::Mine, 400.f, 1100.f));
        if (!g_laid.Get()) return Lacked("no clear floor ahead of the host for the mine");
        StartAct(Act::WalkMine, g_laid.Get(), nullptr);
        return Go(Step::Act, "the walk over the mine");
    case Solo::Seen:
        g_laid.Set(LayImpostor(Me()));
        return TickImpostor();
    default:
        g_search = FarSearch{};
        return Go(Step::Find, "a stand for the far impostor");
    }
}

void Judging() {
    const ViewState view = ReadView();
    const Tally& t = TallyNow();
    // The drill's pre runs on a cancelled call too, its post does not.
    if (t.tickCalls - t.tickRuns >= 2) return Fail(Text(Fault::Cancelled));
    switch (g_leg) {
    case Solo::Flare:
    case Solo::Mine:
        if (t.captures > 1) return Fail(Text(Fault::SecondBlast));
        if (!view.ended) return;
        if (t.captures == 0) return Fail(Text(Fault::NoCapture));
        if (t.own) return LegOver();
        return;
    case Solo::Seen:
        if (view.ended) return Fail("ended before the host's eyes");
        if (t.judged > 0) return LegOver();
        return;
    default:
        if (view.ended) {
            if (t.judged > 0) return LegOver();
            return Lacked("the impostor ended without a judged tick");
        }
        // Two ticks, so that a render of the last 5 s has run out.
        if (t.judged > 1) return Fail(Text(Fault::Stands));
        return;
    }
}

}  // namespace

void AloneTick() {
    if (g_step == Step::World) {
        if (WatchRefused()) return Finish(RV::Outcome::Invalid, std::string("host: ") + Text(Why::NoWatch));
        if (!g_since) Go(Step::World, "the host's settled world and the watch");
        if (coop::host_world_settle::Settled() && Me() && WatchesLive()) {
            GuardHold();
            Go(Step::Begin, "the leg's thing");
        }
    } else if (g_step == Step::Begin) {
        if (Me()) BeginLeg();
    } else if (g_step == Step::Find) {
        LayFar();
    } else {
        if (g_leg == Solo::Unseen) AimSky();
        ReadView();
        if (g_step == Step::Act) {
            Why why{};
            const ActState r = TickAct(why);
            if (r == ActState::Failed) Lacked(Text(why));
            else if (r == ActState::Done) Go(Step::Judge, "the thing's end");
        } else {
            Judging();
        }
    }
    const uint64_t bound = g_step == Step::World || g_leg == Solo::Mine ? kWalkBoundMs : kStepBoundMs;
    if (Ended() || !g_since || ::GetTickCount64() - g_since <= bound) return;
    const std::string missed = std::string(g_what) + " did not come";
    if (g_step == Step::World) return Finish(RV::Outcome::Invalid, missed);
    Lacked(missed);
}

void ResetAlone() {
    g_leg = Solo::Flare;
    g_step = Step::World;
    g_what = "the host's world";
    g_since = 0;
    g_laid.Reset();
    g_invalid.clear();
}

}  // namespace coop::dev::self_end_drill::detail
