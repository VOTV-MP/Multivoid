// coop/dev/lobby_facts_drill.h -- [dev] the proof of the server list's facts and player names against a real master (row
// lobby_facts_drill, VOTVCOOP_LOBBY_FACTS_DRILL; both peers, VOTVCOOP_CAN_DIR on both; `rig: VERDICT lobby-facts PASS|FAIL|INVALID`).
// The HOST is the env host (scenario play); the CLIENT a peer at the main menu with no net role. Each step is decided by an
// event, a bound says INVALID only, and a FAIL ends the run at once.
//  0 no guest: the host signals the master answered a beat with its day, mode and custom flag; the first list built after
//    it (the master's list cache aged out, a second fetch landed) shows that day or a later one, the mode and the flag.
//  1 the client joins the row through the master.
//  2 the host signals its snapshot holds the client's name (or hide) and the master answered a beat asked for after that;
//    the first detail answer after it is judged: the host's nick with its flag, each seat's seconds-in-game within 35 s of
//    the time since the host's stamp of it; the nick the host stored for the client, unless its net.show_my_name is off.
//  3 a find by the host's first three letters holds the host's lobby.
//  4 the host turns net.list_names off and waits for the master to answer that beat; the detail then says names_hidden with
//    no player, and the same find misses.
// Reds on the HOST (lobby_facts_red): names_leak announces names while the switch is off (FAIL at step 4); self_hide_off
// ignores the join's hide-my-name bit (FAIL at step 2 with a hiding client).

#pragma once

#include <windows.h>

namespace coop::dev::lobby_facts_drill {

// The drill's thread, spawned by the harness when the row is set; one per process, the role read from the row. The reds are
// read at coop/net/announce_facts Install, from the lobby_facts_red row, where each breaks its line.
DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::lobby_facts_drill
