// coop/dev/dropper_drill.h -- [dev] the horde's saucer is one, the host's, and helps every player (coop/world/alien_dropper_sync).
//
//   run:  the host's alien summoner lands beside it. Slot 1's copy comes down as far as the host's, says the three hints,
//         heals slot 1 from 40 health and takes its bleeding, and rises before it goes.
//   join: slot 2 comes in once the host's dropper has given its power: its copy is down and heals it.
// The dropper's own graph runs at its own pace. The drill keeps the missiles, the pyramid and the zombies off the host, and
// spends the dropper's zombies early so it leaves.
// The host says `rig: VERDICT dropper PASS|FAIL|INVALID`; a bound says INVALID. Reds: dropper_red, and
// births_red=brings (a joiner's save bears a saucer of its own).
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::dropper_drill {

// Game thread, every pump tick; a latched read when the row is off.
void Tick(coop::net::Session* session);
void OnDisconnect();

}  // namespace coop::dev::dropper_drill
