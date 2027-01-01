// coop/dev/quit_drill.h -- [dev] the game closing itself to end a run, in a session (coop/player/run_end_quit), and the
// mod's spawner making no super physgun outside Sandbox (coop/cheats/cheat_run).
//
// Row quit_drill on the host and ONE guest in a story game, VOTVCOOP_CAN_DIR on both, cheats on for the host and the right
// for the guest. The host prints `quit drill: the host alone is done` when the guest is to be launched.
// `endings`: the host, still alone, is caught by NewBlueprint18_C born on it as the main map makes it: its end must be let
// through, and the drill cuts it. Then the host's spawner (the panel and the spawn menu's click) and the guest's ask must
// make no super physgun; the guest is caught by that creature and by the screen-clearing one (misc NewBlueprint5), the
// host by the locker looker, and the gun is made past the spawner on both. Each end must be refused once and answered: the
// player revived, the HUD there, no pause or black screen, the one that caught ended, the gun gone. Then the guest's Exit
// must close its game. `check`: the catcher born without its spawner's mark must be let through and close the guest's game.
// Every verdict is decided by an event (what the watch said, a revive's cleanup ended, the guest leaving); a wait's end is
// INVALID and names what it waited for. Reds, quit_red on the guest: let, repeat, all (with `check`), gun; on the host:
// spawner. Ends on `rig: VERDICT quit PASS|FAIL|INVALID`: PASS by the host, FAIL or INVALID by either.
#pragma once

#include <windows.h>

namespace coop::dev::quit_drill {

DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::quit_drill
