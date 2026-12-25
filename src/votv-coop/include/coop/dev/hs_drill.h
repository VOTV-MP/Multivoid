// coop/dev/hs_drill.h -- [dev] THE PRODUCT DRILL OF HOSTING FROM THE GAME'S OWN START GAME: it walks the game's own screens, measures
// what the game's Play keeps around lib_C::loadLevel (M1, M2, M3, M6, M7 of the arc) and judges the host intent.
// One peer at the main menu, no session, `hs_drill` on, `hs_drill_slot` naming the slot, `drill_cursor` on. Start game is a posted
// click; Story and the slot row go through their own OnClicked stubs, never past the game's lock on Story (tutorial09). Then:
//   plain Play (hs_drill alone)  single player: PASS at `hs: world ready, no intent`; FAIL at the first intent armed, bound,
//                                dropped or consumed since the call (hs_sp_red arms one: FAIL only at `intent consumed`).
//   host walk (hs_drill_host)    the save notice, the host bar, the window's key steps (hs_drill_window.cpp: Enter and Escape in the
//                                name box, Escape closing the window and the menu's keyboard given back, shown with a control),
//                                the window's Host: PASS at consumed plus `rig: READY hosting` with no surface held;
//                                FAIL at a drop, a failed host notice or a gate hold left after the consume (hs_drill_host.cpp).
//   arms of the host walk        hs_force_early_return, hs_drill_version_back, hs_drill_rehost, hs_drill_expect_fallback, hs_drill_port,
//                                hs_drill_port_busy (hs_drill_port_busy.cpp), hs_drill_relay, hs_drill_expect_alone.
//   new save (hs_drill_newsave)  the game's create form: hs_drill_newsave.cpp.
// Every verdict is decided at its event and said once as `rig: VERDICT hs-drill DONE -- <reason>`; a bound ends INVALID only.
// DEV-ONLY: it posts messages into the game window and loads a save.

#pragma once

namespace coop::dev::hs_drill {

// The frame tail's entry (harness::pump::TickFrameTail): one latched read when the row is off. Game thread.
void Tick();

// RED of the host window's keys (hs_drill_window_red): the window's Escape and Enter handler is to do nothing. One latched read.
bool WindowKeysOff();

// RED of the window's port line (hs_drill_port_red): for an Open port game it is to name the default port, not net.port. One latched
// read.
bool PortRowFixed();

// The busy-port arm (hs_drill_port_busy), whose socket holds net.port. PortHeldByDrill: the host's question about who holds the
// port is to count this process's own sockets. PortCheckOff, its red (hs_drill_port_busy_red): the question is not asked at
// all. One latched read each, any thread.
bool PortHeldByDrill();
bool PortCheckOff();

// The red of the relay arm (hs_drill_relay_red): an Automatic host the master did not take is not asked about net.ice, so it falls
// back to an open port under any policy. One latched read, any thread.
bool RelayCheckOff();

}  // namespace coop::dev::hs_drill
