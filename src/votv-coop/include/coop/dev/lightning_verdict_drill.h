// coop/dev/lightning_verdict_drill.h -- [dev] the two-game drill of the lightning a host owes a player
// (coop/moderation/lightning_verdict), the row lightning_verdict_drill on the host and one guest, VOTVCOOP_CAN_DIR absolute. The
// host leads and says `rig: VERDICT lightning-verdict PASS|FAIL|INVALID`. Every strike is counted at its begin play, on the
// host beside the guest's puppet and on the guest beside its own body.
//   file    a list written by hand, the guest's nick in capitals and no number, owes them ten; the lines' other shapes read.
//   roof    the guest stands in the base's bedroom for more than a minute: no strike.
//   out     half a minute on open ground, a few seconds indoors, then out: the first strike comes a whole minute later. Taken in
//           again after four or more they are left alone, and the file, read anew as after a restart, owes the rest.
//   rest    outside again: ten strikes in all, with no second minute and no eleventh, the guest saw as many, and the file names
//           nobody.
//   press   one strike at a press, the guest unguarded: their health falls. Each machine takes a picture of it, with the game's
//           white flash off (lightning-host.png, lightning-guest.png), where it draws.
//   page    the host's Players page with the guest picked: the second button owes ten, then calls them off (lightning-page.png).
// Red (lightning_verdict_red=roof_off on the host): roof.

#pragma once

#include <windows.h>

namespace coop::dev::lightning_verdict_drill {

DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::lightning_verdict_drill
