// coop/dev/connwords_drill.h -- [dev] the proof of the connection words: that the server browser says how a game is hosted
// by the host's own mode and counts the players already in by their measured links, and that the Players page names a
// peer's link in plain words.
//
// The browser arms run solo at the main menu (no session), drill_cursor on, browser_autoopen off, with
// `net.master_custom` at the rig's fake master started with --conn-mix (its rows cycle: NAT traversal with nobody in, a port
// forwarding game, NAT traversal whose host counts its players by link: relayed 1, direct 2, local network 1). The drill opens the
// browser the way the Join a game button does and finds, by the rows' data and never by index (the list sorts), one shown
// row of each kind: A has no open port and no link counts, B has one, C has none and has counts. For each
// kind in that order it reads the row's link cell, presses the row with posted window messages as a player does (the OS
// cursor belongs to the person at the machine; ui/native_pointer holds the pointer), and when the row is the chosen one
// reads the details pane's two lines. The widgets' text is read through the text block's own GetText (calls::GetText);
// nothing keeps a record of the text that was set. Run with drill_cursor=1: a row is a UButton, which hovers and clicks
// only while Slate sees the held pointer.
#pragma once

//   green     A: cell "", the details column's Hosted with value "NAT traversal / relay" and Players already in value "". B: cell
//             "", value "Port forwarding (UDP)" and "". C: cell "", value "NAT traversal / relay" and "2 direct, 1 relayed, 1 on
//             the host's network". The words are literal English: a run whose interface is not English is INVALID.
//   red_pane  the same, with the pane's mode word taken from the link counts instead of the host's own mode (the old
//             contradiction: a port forwarding game with nobody in read NAT traversal / relay); it must say FAIL at B's pane read.
//   list      two peers, the host judges: the five words ui::link_format::LinkLabel gives for the five link kinds, then,
//             after `rig: READY peer-world-ready`, that the client's row in the roster the Players page reads carries a
//             measured link and that the board's word for it is "Local network" (the rig's peers share a machine, and a
//             loopback link classifies as the local network). Judged on the renderer's return, not a widget.
//   red_list  the list arm with the renderer's Lan word read as the old raw "LAN": FAIL at the first word check.

// The lines are `rig: VERDICT connwords PASS|FAIL|INVALID` (the browser arms) and `rig: VERDICT connwords-list ...` (list).
// A FAIL is said at the read that decides it and runs no later leg; every wait ends INVALID, naming it, past a bound: 90 s per
// browser step, 300 s for the list arm's wait on `peer-world-ready`, 60 s for the client's link to be measured. A master that
// lacks any of the three kinds, a non-English interface, a run without drill_cursor, and a pointer that never reads the row
// as hovered are INVALID. A click handled with its row not chosen says FAIL at once (posted_click::ClickHandled).

namespace coop::dev::connwords_drill {

// True when the run's red arm asks the details pane to take its mode word from the link counts (ui/server_browser_panels).
// Latched on first call; false in every other arm and with the row off.
bool RedPane();

// True when the run's red arm asks the Players page's Lan word to read the old raw "LAN" (ui/link_format). Latched on first
// call; false in every other arm and with the row off.
bool RedList();

// Once per native-browser menu tick. `menu` is the ui_menu_C, `shown` whether the browser says it is open. A no-op unless
// the arm is green or red_pane, and once the verdict is said. Game thread.
void Tick(void* menu, bool shown);

// The menu instance the run was on is gone (the browser tears its screen down): a run holding the pointer says INVALID and
// gives the pointer back, since no tick will come to do it. Game thread.
void OnMenuGone();

// Once per session drill tick. A no-op unless the arm is list, off the host, and once the verdict is said. Game thread.
void TickList();

// `rig: READY <milestone>`: the list arm starts to wait for the client's link on `peer-world-ready`.
void OnMilestone(const char* milestone);

}  // namespace coop::dev::connwords_drill
