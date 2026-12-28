// coop/dev/oil_drill.h -- [dev] the oil prank's stains are every player's (`[dev] oil_drill=live|join`, on the host and slot
// 1; coop/world/spill_sync). The host runs the prank's own event, live with slot 1 in the world, join before it
// is in; tells slot 1 the place of each new stain; slot 1 must hold exactly one at each. The host then ends one stain, and
// slot 1's must go. The host says `rig: VERDICT oil PASS|FAIL|INVALID`. Red, on the host: world_blood_off (live: FAIL; in
// join the save the guest loads holds the stains already). MUTATES the world. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::oil_drill {

void Tick(coop::net::Session* session);

}  // namespace coop::dev::oil_drill
