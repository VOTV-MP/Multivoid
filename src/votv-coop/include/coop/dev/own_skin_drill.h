// coop/dev/own_skin_drill.h -- [dev] the drill of a player's own skin files (row own_skin_drill). The arms, each a
// verdict of its own:
//   wear     host and guest: the host picks a file in play and wears it; the guest sees the backup, is never sent the
//            name, then sees a fall and a hurt, and refuses a forged record naming the file.
//   join     host and guest: the host wears it from the start and the guest joins.
//   restart, restart2  the host alone, two launches (the second with VOTVCOOP_RIG_NO_SEED=1): it is worn with no pick.
//   files    the host alone: what the list shows of good, doubled, empty, large and broken files and of more than 200,
//            and a worn file deleted: the body wears the backup and the ini keeps the pick.
//   menu     the main menu: the list and its pictures there, a pick and Apply.
// The files come from own_skin_dir and are copied into the skins folder under the drill's own names, which it takes out
// again. Verdict 'rig: VERDICT own-skin PASS|FAIL|INVALID'.

#pragma once

#include <windows.h>

namespace coop::dev::own_skin_drill {

// Before the player's skin is read at boot: the settings are remembered, an earlier run's files taken out, and the arms
// that need files or a pick there put them in.
void StageAtBoot();

DWORD WINAPI Thread(LPVOID);

}  // namespace coop::dev::own_skin_drill
