// harness/autotest/autotest_spill_keywalk.cpp -- TEST-ONLY: the spill drill's key_walk arm (config spill_drill=key_walk), a measure
// of whether a grime decal that streams out of the world and back in comes back at the very location bits it left (the bind key
// of the grime lane, coop/interactables/grime_census, row grime_key_measure).
//
// The host walks with the director, the NavMesh route the stage would shorten left whole (DirectorGoal::walkFromHere: the route
// is what this arm measures), from where it stands to the KPP gate and back to the base's bed spot, so the decals between stream
// out and in. Each leg ends on the director's own result; one that does not arrive says INVALID with the director's reason.
// After the walk the host waits for full grime passes (the lane reads a returned decal at a full pass) and says
// `spill-drill: key_walk streamedOut=<k> restream=<m> equal=<e>`, then PASS: a measure passes whenever its walk completed.
// The client only stands in its world, its lane running, and waits for the host's word.

#include "autotest_spill_detail.h"   // co-located private header (src tree, not include/)

#include "harness/autotest/peer_signal.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"
#include "coop/interactables/grime_census.h"
#include "coop/player/shelter_spot.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile_names.h"
#include "ue_wrap/engine/engine.h"

#include <string>

namespace harness::autotest::spill_drill {
namespace {

namespace DIR = coop::director;
namespace PN = ue_wrap::profile::name;
namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
namespace SS = coop::shelter_spot;

constexpr float kReachCm = 100.f;     // the director's walk ends this near the spot
constexpr int kLegBoundS = 900;       // the director's own deadline for a walk of about 800 m
constexpr int kPassBoundS = 180;      // the full passes after the walk: the grime lane's hub reads the world within its backstop
constexpr uint32_t kSettlePasses = 2; // full passes of the host's lane after the last leg, which read what streamed back in
constexpr int kHostWordBoundS = 2400; // the client waits out both legs of the host's walk

// One leg, walked by the director; the director's reason when it does not arrive.
bool WalkLeg(const ue_wrap::FVector& to, std::string& why) {
    DIR::DirectorGoal goal;
    goal.targetPos = to;
    goal.reachCm = kReachCm;
    goal.walkFromHere = true;
    goal.epoch = DIR::WalkEpoch();
    DIR::ControlManager mgr;
    DIR::AddWalkToProcesses(mgr, goal);
    mgr.Run(goal, kLegBoundS);
    if (goal.reached) return true;
    why = goal.failReason[0] ? goal.failReason : "the walk ended short";
    return false;
}

void Abort(const std::string& why) {
    PS::Mark("kw_done", "ABORT");
    RV::Say("spill-drill", RV::Outcome::Invalid, "key_walk: %s", why.c_str());
}

}  // namespace

bool KeyWalkArm() {
    return coop::config::ResolveEnum(::coop::config_registry::rows::spill_drill) == "key_walk";
}

void KeyWalkHost() {
    if (!PS::Await("client_ready", 480)) return;
    if (!coop::grime_census::Measuring()) {
        Abort("the grime_key_measure row is not set, so nothing is measured");
        return;
    }
    SS::Target bed;
    ue_wrap::FVector start{};
    OnGameThread([&] {
        void* const me = Me();
        if (me) bed = SS::Choose(me);
        if (me) ue_wrap::engine::TryGetActorLocation(me, start);
    });
    UE_LOGI("spill-drill: key_walk: the host starts at (%.0f %.0f %.0f)", start.X, start.Y, start.Z);
    if (bed.kind != SS::Kind::Bed) {
        Abort("the base has no bed spot to walk back to");
        return;
    }
    std::string why;
    if (!WalkLeg({PN::kKPPSpawnX, PN::kKPPSpawnY, PN::kKPPSpawnZ}, why)) {
        Abort("the walk to the KPP gate did not arrive: " + why);
        return;
    }
    UE_LOGI("spill-drill: key_walk: the host stands at the KPP gate");
    if (!WalkLeg({bed.x, bed.y, bed.z}, why)) {
        Abort("the walk back to the bed spot did not arrive: " + why);
        return;
    }
    UE_LOGI("spill-drill: key_walk: the host stands at the bed spot");
    uint32_t from = 0;
    OnGameThread([&] { from = coop::grime_census::Tallies().fullPasses; });
    const bool passed = WaitFor([&] { return coop::grime_census::Tallies().fullPasses >= from + kSettlePasses; }, kPassBoundS);
    if (!passed) {
        Abort("the grime lane completed no full pass after the walk back");
        return;
    }
    coop::grime_census::Tally t;
    OnGameThread([&] { t = coop::grime_census::Tallies(); });
    UE_LOGI("spill-drill: key_walk streamedOut=%u restream=%u equal=%u", t.streamedOut, t.restream, t.equal);
    UE_LOGI("spill-drill: VERDICT PASS");
    RV::Say("spill-drill", RV::Outcome::Pass, "key_walk streamedOut=%u restream=%u equal=%u", t.streamedOut, t.restream, t.equal);
    PS::Mark("kw_done", "PASS");
    UE_LOGI("spill-drill: DONE on host fails=%d", g_fails);
}

void KeyWalkClient() {
    if (!HostPuppetUp()) return;
    PS::Mark("client_ready");
    std::string word;
    if (!PS::AwaitText("kw_done", word, kHostWordBoundS)) return;
    UE_LOGI("spill-drill: DONE on client fails=%d", g_fails);
}

}  // namespace harness::autotest::spill_drill
