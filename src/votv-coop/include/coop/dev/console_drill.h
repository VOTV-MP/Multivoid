// coop/dev/console_drill.h -- [dev] the SAT consoles' drill: a player's steps at a console, what a console prints, and a
// broken server's alert on every terminal.
//
// Three peers (a host and two clients), the console_drill row on each: a comma list of box, print and alert, run in the
// order written. box: slot 1 walks from one console's box into another's; the host's terminal keeps its name and slot
// 1's shows the console it stands at. print: slot 1 and then the host type a line that only prints at one console, and
// slot 2 at that console reads both. alert: the host breaks a server with the desk's Server Alert fitted; every
// terminal holds its line once and both guests' consoles ring. The host says the one verdict, rig: VERDICT console.
// Reds: sat_box_off, sat_print_off, alert_terminal_off, server_alert_cue_off (the host), server_alert_ring_off (the
// guests); a red run fails once every armed red was seen, and says INVALID for one that no check showed.
// MUTATES the world (the alert part: the module and a broken server). Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::console_drill {

void Tick(coop::net::Session* session);

// The session ended: the drill starts over with the next.
void OnDisconnect();

}  // namespace coop::dev::console_drill
