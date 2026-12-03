// coop/dev/a1_drill.h -- [dev] the main effects of five adopted requests that had no drill (the a1_drill row, VOTVCOOP_A1_DRILL,
// both peers, VOTVCOOP_CAN_DIR on both; MUTATES the world: a fog is started, the skin-lines settings are changed). One verdict
// per arm, `rig: VERDICT a1-<arm> PASS|FAIL|INVALID`, each decided by an event. The arms and their reds are below.

#pragma once

#include <windows.h>

namespace coop::dev::a1_drill {

// deep (#253): the host calls the game's own self-calling lib_C::end and its watch cancels the recursion at the 257th watched
// body; the script gate must have named the loop by then. The game ends the run with its own QuitGame as the recursion
// unwinds, so this arm ENDS THE PROCESS by design, after the verdict has reached the log. Host only. The red is a1_deep_red:
// the gate's depth for naming a loop is raised past reach and the drill FAILs at the cancel.

// fog, fogjoin (#266): the host starts a rolling fog (after the client is in, or before it joins, so the join's snapshot
// carries it); the client's own fog actor must hold the host's noise time within kFogTimeTol after its own roll over the
// FIRST host state. The reds: weather_fog_time_off on the client, weather_fog_early_off on the host (it announces before its
// time is rolled).
// travel (#257): each peer in turn dispatches lib_C::loadLevel to a sub-level; it must be cancelled with the session still
// standing and the player told why. The red is sub_level_refuse_off on either peer.

// skin, skinjoin (#267): the host's skin announces reach the client. Phase 1, the host's chat.skin_changes was set off before
// the client's join: the line is held back. Phase 2, the host switches it on live and the client turns its own
// ui.chat.skin_changes off: held back. Phase 3, both on: shown. skinjoin runs a second client life (a rejoin) with the host's
// setting off again: phase 1 alone, which reads the replicated setting at a join; its verdict comes after that life. The
// client prints a LIFE n DONE line for the rig's rejoin marker. The red is skin_line_filter_off on the client.

// The drill's thread, spawned by the harness when the row is set; one per process, the role read from the config.
DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::a1_drill
