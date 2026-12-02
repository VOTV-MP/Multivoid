// coop/dev/sat_console_drill_holds.h -- [dev] the SAT consoles' claims: each console is held by one player, and two
// different consoles are held at once. The `holds` arm of sat_console_drill (set on BOTH peers, one client).
//   HOST   -- enters the first console (by name) as the game's enter ends, once the client's world is ready, and holds it.
//             Its table must keep the host as the console's holder to the end of the run.
//   CLIENT -- once the host's hold is in its table, enters the second console: both must be held at once (host on the
//             first, client on the second). Then it leaves its console and enters the HOST's: the entry must be refused
//             (put out of the console again) with the host's hold kept.
// Every verdict is decided by an event: a claim in the table, the client's interface falling after it entered. The run
// ends on "[SAT-DRILL] client DONE" (--done-marker); "[SAT-DRILL] FAIL" is the lane failing (--fail-marker),
// "[SAT-DRILL] ABANDONED" the drill unable to do its part (--dead-marker). The red: sat_console_one_key=1 on both peers
// makes every console one claim, so the client's entry into its own console is refused and the drill must FAIL.

#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::dev::sat_console_drill {

// The two consoles a drill's peers use: the desk's panels in the order of their names, the host at the first and the
// client at the second. False while fewer than two stand (the desk is not live). Game thread.
bool DrillPanels(void*& hostPanel, void*& clientPanel);

// This peer's player enters `panel`'s console as the game's panel does: the shared terminal names the panel, the
// terminal becomes the active interface, and (TickEnterTail, every tick) the terminal's own Enter follows three ticks on,
// as the panel's DelayFrames(3) leaves it. False when the player, the terminal or the entry is missing. Game thread.
bool EnterConsole(void* panel);
void TickEnterTail();

// Whether this peer's table holds `panel`'s console for `slot`: the claim the occupancy lane keeps, an event a drill
// waits on before it types at the console. Game thread.
bool HoldsConsole(void* panel, uint8_t slot);

namespace holds {

// Game thread, once per pump tick, while sat_console_drill=holds.
void Tick(coop::net::Session* session);

// The per-session half.
void OnDisconnect();

}  // namespace holds
}  // namespace coop::dev::sat_console_drill
