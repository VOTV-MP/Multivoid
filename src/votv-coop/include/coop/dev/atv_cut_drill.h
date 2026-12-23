// coop/dev/atv_cut_drill.h -- [dev] the ATV cut drill: a copy put back on its author's pose lies as it lay and takes the author's
// motion. Two peers, the row `atv_cut_drill` on both. The host sits in the ATV of its save and parks it. The client reads how its
// parked copy lies (a line, judged by nothing) and judges two cuts by the corrector (coop/interactables/atv_drill_events kCut):
//   1 the copy moved aside and put back: its body stays at its height (red `axle_wheels`, the game's shorter teleport)
//   2 the copy turned and thrown aside: right after the cut its root moves at the author's speed (red `keep_speed`, no velocity written),
//     and with its rear axle turned beforehand it lies there, not put back again (red `axle_loose`, the axle left at its own angle)
// Both on the flat ground the ATV stands on, then on a slope the host's ATV is put on. There the host's ATV then crawls and rests:
// the copy follows without a jump and its axle, turned meanwhile, is put right where it stands (reds `slow_nudge`, `crawl_off`,
// `axle_rest`). Ends on `rig: VERDICT atv-cut PASS|FAIL|INVALID`.

#pragma once

#include <windows.h>

namespace coop::dev::atv_cut_drill {

// The drill thread for the harness dispatch (CreateThread): the host, or the client in slot 1.
DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::atv_cut_drill
