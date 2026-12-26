// harness/autotest/autotest_wisplane.cpp -- wisp mirror-lane end-to-end smoke driver.
// HOST-ONLY (the client observes over the wire); drives the whole event-swarm lifecycle:
//   1. T+55s  ForceNow("wisps") through HostFire, plus TB_event_wispSwarm's own overlap --
//             the events Complete now seam -- so trigger_wispSwarm_2's ubergraph spawns up to 32
//             wisp_C by EX_CallMath BeginDeferred. Each spawn must be CAUGHT by the
//             Func-thunk (host log "npc-sync[births]: enrolled 'wisp_C' eid=N") and
//             MIRRORED (client log "materialized mirror ... class='wisp_C'"). Pose streams
//             as they descend; the fade-in fires on the landing edge (DriveWispLanding).
//   2. T+130s SetTimeFraction(0.5) -- midday sun. A LANDED wisp's next tick fails the
//             night-band check -> 3 s fade -> EX_VirtualFunction self-destroy, which the K2
//             PRE cannot see, so the retire at its end of play broadcasts it (host log
//             "npc-sync[retire by eid]: Npc eid=N"; client OnDestroy lines).
//   3. T+165s DONE marker. The assert is the LOG DIFF: enrolled == materialized > 0,
//             retire by eid == client destroy, zero errors.
// Gated by env VOTVCOOP_RUN_WISPLANE_TEST=1 (the autonomous harness only; not an ini flag).

#include "harness/autotest.h"

#include "coop/dev/event_force.h"
#include "coop/dev/set_clock.h"
#include "coop/config/config.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <string>

namespace harness::autotest {

void RunAutonomousWispLaneTest() {
    if (IsClientRole()) {
        UE_LOGI("wisplane_test: not host -- this routine is host-only (client observes via wire)");
        return;
    }
    UE_LOGI("wisplane_test: starting on host (waiting 55 s for world + client transport)");
    ::Sleep(55000);

    if (!coop::dev::event_force::ForceNow("wisps")) {
        UE_LOGW("wisplane_test: VERDICT FAIL -- ForceNow('wisps') refused");
        return;
    }
    UE_LOGI("wisplane_test: wisps FORCED -- swarm spawn window open (~32 wisp_C over <=32 s); "
            "expect host [births] enrolled lines + client materialized wisp_C mirrors");
    ::Sleep(75000);  // 32 spawns x <=1 s + enroll drains + landing margin

    UE_LOGI("wisplane_test: spawn window over -- forcing MIDDAY sun (despawn leg: landed wisps "
            "fail the night-band check -> fade-out -> PE-invisible self-destroy -> the retire at "
            "its end of play must broadcast EntityDestroy)");
    coop::dev::set_clock::SetTimeFraction(0.5f);
    ::Sleep(35000);  // fade (~3 s) + destroy + retire + client teardown margin

    // NOTE: keep this marker free of the grep tokens the assert counts (enrolled / retire by eid /
    // error) -- a self-matching marker inflated the first run's counts by one.
    UE_LOGI("wisplane_test: DONE -- assert via log diff (see autotest_wisplane.cpp header)");
}

DWORD WINAPI WispLaneTestThread(LPVOID /*arg*/) {
    RunAutonomousWispLaneTest();
    return 0;
}

}  // namespace harness::autotest
