// coop/dev/hexpillar_drill.h -- [dev] the two-game drill of the basalt pillars (coop/world/hexpillar_sync), the row
// hexpillar_drill on the host and client 1. The host leads and says 'rig: VERDICT hexpillar PASS|FAIL|INVALID'.
//   play  a stone the host digs up becomes one pillar on both games; it grows on the guest as on the host, set tall and then
//         by its own steps; an explosion on the guest's screen leaves its copy; set 10 m high, it takes one swing of the
//         guest's at a point of its side over 3.2 m up, from a stand beside it; the guest's axe breaks it for both (that
//         swing may be the one that breaks it).
//   join  a pillar that stood before the guest came, born past the birth catch (births_red=host on the host) as a save's is:
//         the walk shares it, and the guest, whose own save load holds it too, has one pillar at the host's height.
// What the host's messages bring is judged behind a marker the host sends after them; a bound says INVALID.
// Reds (hexpillar_red): grow, gate, claim, foot (play: foot fails at the high swing), walk, birth (join: the host);
// births_red=host (play: the host: nothing shares the dug pillar) and births_red=brings (join: the guest: its save load's
// own pillar stands beside the copy).

#pragma once

#include <windows.h>

namespace coop::dev::hexpillar_drill {

DWORD WINAPI Thread(LPVOID);

}  // namespace coop::dev::hexpillar_drill
