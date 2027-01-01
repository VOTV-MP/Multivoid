// coop/dev/lightning_drill.h -- [dev] the drill of /lightning and the host's notice (coop/moderation/lightning,
// host_notice). Ini lightning_drill / env VOTVCOOP_LIGHTNING_DRILL on both peers (a host and one guest),
// VOTVCOOP_CAN_DIR absolute. The host leads and alone says `rig: VERDICT lightning PASS|FAIL|INVALID`; the first failed
// step ends the drill. Both players are held invincible and unable to fall. Each step ends on an event: a command's
// answer, the run's end, the host's marker behind its strikes, or the host's acceptance of a nest.
//   strikes: the host orders three strikes at the guest; the run ends after three, and each peer counted three beside the
//   guest. right: the guest, holding the cheats right alone, orders one at itself and is refused, with no strike.
//   granted: the host gives it multivoid.lightning; the same order makes one strike on both peers. cut: of
//   an order of ten, a second order is turned down while it stands, and the host's turning cheats off ends it. off: an
//   order with cheats off is answered with the cheats-off line and makes no strike. nests: the guest lays out twenty
//   bird nests, and the host is told at the twentieth and not before.
// Reds (lightning_red on the host): once (a run ends after its first strike: strikes fails), notice (nests are not
// counted: nests fails).

#pragma once

#include <windows.h>

namespace coop::dev::lightning_drill {

// The drill's thread, spawned by the harness when the row is on; one per process, the role read from the config.
DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::lightning_drill
