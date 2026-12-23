// coop/dev/pause_players_drill.h -- [dev] the proof of the pause menu's Players page (ui/pause_players/pause_players.h), one arm per run.
//
// The single-peer arms run on the host, in a session of a fresh world (menu_autoload, `rig: READY hosting`); the two-peer arms
// run on both peers, each reading the same row, and start on the client at `rig: READY joined`. With drill_cursor on and an
// English interface, the drill opens the pause menu as the player does (the Escape event), presses the Players button and the page's
// buttons with posted mouse messages, and judges each arm on the event it names.
//
// The lines are `rig: VERDICT pause-players-<arm> PASS|FAIL|INVALID`. A FAIL is said at the read that decides it and runs no
// later leg; a time bound only says INVALID.
//
// The host's tools (pause_players_drill_tabs.cpp and pause_players_drill_admin.cpp):
//   tabs       the host alone: the panels layout, a ban by command shows in Banned by itself, its panel, Unban, the tabs
//   admin      two players: the buttons for everyone, the ban window (double clicks, Escape, a typed reason), the
//              guest's end notice and the lists; VOTVCOOP_CAN_DIR must be set on both. Its second red,
//              admin_tail_red, lets the click that closes the window press what stands beneath

#pragma once

// The arms:
//   open       enterPause fired once; the page built with every delegate bound; the menu's resume closed it
//   perf       100 synthetic rows: at most ten card widgets live; the cost of a row change and of a scroll step
//   stale      a card is picked, the list scrolled, Kick pressed: the host's reply names the picked player
//   armtwice_crem  the first crematorium press arms, survives a ping change of the row and the host says nothing; the second
//              acts (armkeep is the same script, its red drops the arm at the ping change)
//   reconcile  Players, the game's Settings, its Back, Players shows the page
//   resume     the menu's resume with the page up closes it and drops the pick; the next open starts clean
//   joinleave  synthetic rows joining and leaving move the count line and drop the pick; `listed`: the toggle hides and re-lists the game
//   clipboard  Copy of a test code reads back with the exclusions; the 60 s clear empties it, or leaves a changed clipboard alone
//   highlight  the Players button's tint and its label's colour equal Help & Info's at each of 20 label changes
//   ownmic     the own row's check mutes and unmutes the microphone; with none open the check goes, and the card and one hint say so
//   port       the port line names the listening port, set off the default; its Copy puts the number alone on the clipboard
//   cheats     net.cheats off: nothing of them stands, I am stuck moves the player; on under the page brings them back
// The two-peer arms are told in pause_players_drill_peers.cpp, the three-peer `rights` and its host-alone form
// `rightsalone` in pause_players_drill_rights.cpp. A `<arm>_red` switches off the path its arm tests: FAIL.

namespace coop::dev::pause_players_drill {

// `rig: READY <milestone>`: the host starts at `hosting`, a client at `joined` (a second `joined` of one process counts).
void OnMilestone(const char* milestone);

// Once per frame tail. A no-op unless an arm is set, and once the verdict is said. Game thread.
void OnFrameTail();

}  // namespace coop::dev::pause_players_drill
