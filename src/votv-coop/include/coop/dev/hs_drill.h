// coop/dev/hs_drill.h -- [dev] THE PRODUCT DRILL OF HOSTING FROM THE GAME'S OWN START GAME: it walks the game's own screens, measures
// what the game's Play keeps around lib_C::loadLevel and judges the host intent. One peer at the main menu, no session, `hs_drill`
// on, `hs_drill_slot` naming the slot, `drill_cursor` on. Start game is a posted click; Story and the slot row go through their own
// OnClicked stubs, never past the game's lock on Story (tutorial09). Then:
//   plain Play (hs_drill alone)  PASS at `hs: world ready, no intent`; FAIL at the first intent armed, bound, dropped or consumed.
//   host walk (hs_drill_host)    the save notice, the host bar, the window's key steps (hs_drill_window.cpp), the window's Host:
//                                PASS at consumed plus `rig: READY hosting` with no surface held; FAIL at a drop, a failed host
//                                notice or a gate hold left after the consume (hs_drill_host.cpp). Its arms: the hs_force_* and
//                                hs_drill_* rows of the config table.
//   drop-downs (hs_drill_rows)   in place of the key steps, the two picks by posted clicks (hs_drill_rows.cpp).
//   new save (hs_drill_newsave)  the game's create form (hs_drill_newsave.cpp).
// Every verdict is decided at its event and said once as `rig: VERDICT hs-drill DONE -- <reason>`; a bound ends INVALID only.
// DEV-ONLY: it posts messages into the game window and loads a save.

#pragma once

namespace coop::dev::hs_drill {

// The frame tail's entry (harness::pump::TickFrameTail): one latched read when the row is off. Game thread.
void Tick();

// RED of the host window's keys (hs_drill_window_red): the window's Escape and Enter handler is to do nothing. One latched read.
bool WindowKeysOff();

// RED of the window's port line (hs_drill_port_red): for a port forwarding game it is to name the default port, not net.port. One
// latched read.
bool PortRowFixed();

// RED of the drop-downs' leg (hs_drill_rows combodeaf): the window's choice handler is to do nothing. One latched read.
bool ComboDeaf();

// RED of the keys on an open list (hs_drill_rows keysdeaf): the window is to take Escape as if no list were down. One latched read.
bool ListKeysOff();

// The busy-port arm (hs_drill_port_busy), whose socket holds net.port. PortHeldByDrill: the host's question about who holds the
// port is to count this process's own sockets. PortCheckOff, its red (hs_drill_port_busy_red): the question is not asked at
// all. One latched read each, any thread.
bool PortHeldByDrill();
bool PortCheckOff();

// The red of the relay arm (hs_drill_relay_red): a NAT traversal host the master did not take is not asked about net.ice, so it
// falls back to an open port under any policy. One latched read, any thread.
bool RelayCheckOff();

}  // namespace coop::dev::hs_drill
