// coop/dev/wire_drill.h -- [dev] the two-game drill of the wires (coop/props/wire_sync), the row wire_drill on the host and
// client 1. The host leads and says 'rig: VERDICT wire PASS|FAIL|INVALID'. Every wire is drawn by the wire tool's own calls
// (a wire_C spawned, attach_a, attach_b) and cut by its menu's own action; the guest holds the tool, which the host asks
// of a draw.
//   play  the guest's drawn wire is taken down and made by the host, one on both games under one key; the host's own
//         reaches the guest; the guest draws from another wire's end; the guest's cut leaves its copy until the host's; the
//         host's cut takes the guest's copy; a far ask, a cut of no wire and an end of no kind are refused, by reason.
//   join  two wires and one drawn from the second's far end, before the guest comes, so its save holds all three, loose.
//         Once the host has taken that save, the second is cut and a fourth drawn: the guest comes to the three that stand
//         on the host, under the host's keys, the chained one tied to the prop the cut one stood on.
// A FAIL is decided on an event: behind its act the guest sends an ask the host refuses, and its counted refusal says the act
// was judged; before it counts its wires the guest waits for a number the host sent after its own. A bound says INVALID.
// Reds (wire_red): ask, cut, hand (the guest), told, judge (the host), join, unchain (the host, the join arm).

#pragma once

#include <windows.h>

namespace coop::dev::wire_drill {

DWORD WINAPI Thread(LPVOID);

}  // namespace coop::dev::wire_drill
