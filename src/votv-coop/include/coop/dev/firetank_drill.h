// coop/dev/firetank_drill.h -- [dev] the Firetank reaches a guest (`[dev] firetank_drill=live|join`, on the host and slot 1;
// coop/creatures/firetank_sync). The host judges and says `rig: VERDICT firetank PASS|FAIL|INVALID`.
//   live: the host drops a Firetank's box by slot 1 and goes to the base bed. Slot 1's copy must have the host's height to fall from; once the
//     Firetank is out slot 1 must have one and no more; slot 1 walks to it (coop/dev/director) until it fires by its
//     own sight, and the copy's flame must be on; when the flame has reached slot 1's body on the host, slot 1's own
//     player must have been set alight. A walk that fails is INVALID. Reds, on the host: firetank_red=birth, flame,
//     burn (FAIL).
//   join: a Firetank the birth catch passes by, as it does one of the host's save, stands with its flame on before slot 1 is
//     in; slot 1 must have it once, its flame on. Reds, on the host: firetank_red=walk, birth (FAIL).
// MUTATES the world; slot 1 can die. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::firetank_drill {

void Tick(coop::net::Session* session);

}  // namespace coop::dev::firetank_drill
