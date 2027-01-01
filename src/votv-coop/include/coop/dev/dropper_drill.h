// coop/dev/dropper_drill.h -- [dev] the horde's saucer is one, the host's, and helps every player (coop/world/alien_dropper_sync).
//
//   run:  the host's alien summoner lands beside it. Slot 1's copy comes down as far as the host's, says the three hints,
//         heals slot 1 from 40 health and takes its bleeding, and rises before it goes.
//   join: slot 2 comes in once the host's dropper has given its power: its copy is down and heals it.
//   return: slot 1 leaves after the second hint and comes back once the power is given: its copy is down, says the power's
//     hint and heals it from 40 health. The rig relaunches slot 1 on its `c1 leaving` line, holds it until the host's
//     `host power` line and sets VOTVCOOP_DROPPER_REJOIN for the returned process. It shows that a returned guest is healed
//     by the standing steps, not that the host's record outlived the leave: the joiner's function reads down and power
//     from the saucer itself.
// The dropper's own graph runs at its own pace. The drill keeps the missiles, the pyramid and the zombies off the host, and
// spends the dropper's zombies early so it leaves.
// The client judges behind a drill marker the host sends after what it was told, once its copy's saucer has stopped and
// its health is back; wrong droppers or hints fail at once, a saucer stopped elsewhere than the host's says INVALID, as
// a bound does. The host says `rig: VERDICT dropper PASS|FAIL|INVALID`. Reds: dropper_red, and births_red=brings (a
// joiner's save bears a saucer of its own).
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::dropper_drill {

// Game thread, every pump tick; a latched read when the row is off.
void Tick(coop::net::Session* session);
void OnDisconnect();

}  // namespace coop::dev::dropper_drill
