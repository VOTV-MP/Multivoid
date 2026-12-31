// coop/dev/gray_drill.h -- [dev] the Grays' event reaches a guest (`[dev] gray_drill=live|join`, on the host and slot 1;
// coop/creatures/gray_host, coop/interactables/atv_host_sync). The host judges and says `rig: VERDICT grays
// PASS|FAIL|INVALID`.
//   live: the host fires graysforest and slot 1's ATV must read locked; the host has the controller bear its Grays and puts
//     one on slot 1's body, which must be punched, and lie down, where the host's player is not; the controller ends
//     a minute later and slot 1's ATV must read free. Reds, on the host: gray_red=touch, gray_red=lock (FAIL).
//   join: the event is fired before slot 1 is in the world; its ATV must read locked once it has joined. Red: gray_red=lock.
// MUTATES the world. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::gray_drill {

void Tick(coop::net::Session* session);

}  // namespace coop::dev::gray_drill
