// coop/dev/own_roll_drill.h -- [dev] the two-game drill of the level's own rolls (coop/world/spawn_authority) and the green
// fire (coop/world/greenfire_sync), the row own_roll_drill on the host and one client started late, on the line
// `[OWNROLL-DRILL] the fire stands at half`. The host leads and says 'rig: VERDICT ownroll PASS|FAIL|INVALID'; the run ends
// at the first failed check (the refusals' step names every one that fails). Its steps:
//   fire   the host alone, at the base: the clock at day 8, 00:00 and stopped, its spawner raises the fire, 120 touches.
//   join   the guest comes and reads the fire by its element: 120 left, one fire on its game after its spawner's tick.
//   rows   the guest calls each level roll of the nine this build refuses: refused once, and nothing born.
//   cross  gifts, a sugarcane, the altar's mound at 3:00 and the rune of an air box stood on open ground in each game (the
//          level's own hangs 800 m up, where no player stands), each on both games.
//   prop   the flying prop, rolled for the guest: it rests at one place on both, and one the guest looks toward stays.
//   spray  the guest sprays the fire until the host's count falls; its own copy refuses its touches.
//   end    the count to 8, then none: the guest's copy plays its own ending past the host's destroy; nothing unlocks.
// What the host's messages bring is judged behind a marker the host sends after them; a bound says INVALID.
// Reds (own_roll_red): rows (rows), shove (prop), seen (prop), fire_birth (join), fire_count (end), fire_end (end).
// Run with net.cheats=1, new_game_rules=enableHolidays=0 and perf_probe=1, which hooks the present its frame waits count.

#pragma once

#include <windows.h>

namespace coop::dev::own_roll_drill {

DWORD WINAPI Thread(LPVOID);

}  // namespace coop::dev::own_roll_drill
