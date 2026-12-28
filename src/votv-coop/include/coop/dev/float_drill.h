// coop/dev/float_drill.h -- [dev] the Ariral float is every player's (`[dev] float_drill=live|join`, on the host and slot 1;
// coop/world/ariral_float_sync). The host runs the event, live with slot 1 in the world, join before it is in. Once some
// props have risen it tells slot 1 where they are: slot 1's copies must be there and its show on. Once they have come to
// rest it tells it again: the copies must lie there and the show be over. The host says `rig: VERDICT float
// PASS|FAIL|INVALID`. Reds, on the host: float_red. MUTATES the world. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::float_drill {

void Tick(coop::net::Session* session);

}  // namespace coop::dev::float_drill
