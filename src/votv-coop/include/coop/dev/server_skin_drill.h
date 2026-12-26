// coop/dev/server_skin_drill.h -- [dev] the two-game drill of the skin file the host wears, given to its guests (row
// server_skin_drill). Every verdict reads the mesh on the guest's copy of the host, or a denial or a count that came; the
// waits end on events, and a bound only says INVALID. The arms, each a verdict of its own:
//   yes      the guest says yes and sees the host's file; a second file gets a line and the backup until a yes from the
//            Players page; the file taken off leaves the shipped skin; the host alone again wears its file as before.
//   no       the guest holds the same file and wears it, says no, and sees the backup with nothing asked for.
//   folder   the guest holds the same file, says yes, and sees the backup until the host sends it.
//   adult    an adult file gets no row; a row forged for it is refused when the file lands.
//   private  an ask for a file nobody wears is denied, and a record a guest sends naming it is taken as its own skin.
//   join     the host's word that its list is whole waits for its pick; the guest sees the file, and again after a rejoin
//            (run with --rejoin and --rejoin-marker "server_skin: the guest is ready to rejoin").
// The red of an arm is the row server_skin_drill_red, one rule broken. The files are made from own_skin_dir's real_sci
// with another title, put into the skins folder and taken out again. Verdict 'rig: VERDICT server-skin PASS|FAIL|INVALID'.

#pragma once

#include <windows.h>

namespace coop::dev::server_skin_drill {

// Before the player's skin is read at boot: the settings are remembered, an earlier run's files taken out, the arm's files
// and pick put there, and the arm's holds and red set.
void StageAtBoot();

DWORD WINAPI Thread(LPVOID);

}  // namespace coop::dev::server_skin_drill
