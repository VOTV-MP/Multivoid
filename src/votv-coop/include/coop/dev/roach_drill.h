// coop/dev/roach_drill.h -- [dev] the roach lane's client-side effects (the roach_drill row, VOTVCOOP_ROACH_DRILL, both
// peers, VOTVCOOP_CAN_DIR on both; MUTATES the world: roaches are added, and the client's food is set).
//
// take: cockroachMaster_C::addRoach adds nothing past the master's maxAmount (its Blueprint tests `count < maxAmount`
// before any other), so a client asked for more than its cap can hold rebuilt at every snapshot. The client sets its own
// cap to 3; the host adds eight roaches around its player with its own addRoach. The client must settle at 3 roaches and
// then apply two more snapshots without a rebuild (the host's keepalive); a rebuild past the cap is FAIL, said at the
// rebuild. `rig: VERDICT roach-take`. The red is roach_take_all_off on the client: every host roach is asked of it.
// look: summonRoach gives each roach the burger mesh with the chance 1 - food/15. The client sets its own food to 0, the
// host adds the roaches, and a roll of the look that passed over three roaches must have left the burger mesh on every
// one, read off the component, not off the lane's own record. `rig: VERDICT roach-look`. The red is roach_look_off on the
// client: the roll sets no mesh. The client says its own FAIL and INVALID; the host says PASS. interval: below.

#pragma once

#include <windows.h>

namespace coop::dev::roach_drill {

// The interval arm: the look is rolled again by the summoner's own tick interval, read from its class through the parents
// (GetActorTickInterval is Actor's, not the summoner's). The client is fed when the host's roaches arrive and the first roll
// leaves them the roach mesh; its food is then set to 0, and a later roll with no rebuild must turn every roach to the burger
// mesh. `rig: VERDICT roach-interval`. The red is roach_interval_off on the client: the interval's read fails, said as the FAIL.

// The glide arm also reads each client copy's rotation back and fails on one turned past the host's turns, or on a
// rebuild. The stomp arm: the client steps on one of its roaches by the call its footstep makes; exactly one ask, the
// host's count down by one, no rebuild on the client, one husk of the host's with a lifespan and that husk alone on the
// client is the PASS. `rig: VERDICT roach-stomp`. The reds are roach_ask_off on the client, nothing is asked, and
// roach_husk_off there, its own game leaves the husk.

// The drill's thread, spawned by the harness when the row is set; one per process, the role read from the config.
DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::roach_drill
