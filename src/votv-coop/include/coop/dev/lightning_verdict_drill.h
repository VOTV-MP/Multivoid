// coop/dev/lightning_verdict_drill.h -- [dev] the two-game drill of the lightning a host owes a player
// (coop/moderation/lightning_verdict), the row lightning_verdict_drill on the host and one guest, VOTVCOOP_CAN_DIR absolute. The
// host leads and says `rig: VERDICT lightning-verdict PASS|FAIL|INVALID`. Every strike is counted at its begin play, on the
// host beside the guest's puppet and on the guest beside its own body.
//   file      a list written by hand, the guest's nick in capitals and no number, owes them ten.
//   roof      the guest stands indoors for more than a minute: no strike.
//   out       outside, a few seconds indoors, outside again: the first strike a whole minute later. Indoors again: no more.
//   rest      outside again: ten in all with no second minute, the guest saw as many, and the file names nobody.
//   press     one strike at a press, the guest unguarded: their health falls. Pictures lightning-host.png, lightning-guest.png.
//   feathers  a sixth bird's nest laid out owes the guest ten and says why; five, or the rule off, owe nothing (feather_watch).
//   host      the same for the host's own nests; the host is struck after a minute outside and left alone indoors.
//   page      the picked guest's second button on the Players page owes ten, then calls them off (lightning-page.png).
// Red (lightning_verdict_red=roof_off on the host): roof.

#pragma once

#include <windows.h>

namespace coop::dev::lightning_verdict_drill {

DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::lightning_verdict_drill
