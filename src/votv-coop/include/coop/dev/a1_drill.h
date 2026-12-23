// coop/dev/a1_drill.h -- [dev] the main effects of five adopted requests that had no drill (the a1_drill row, VOTVCOOP_A1_DRILL,
// both peers, VOTVCOOP_CAN_DIR on both; MUTATES the world: a fog is started, the skin-lines settings are changed). One verdict
// per arm, `rig: VERDICT a1-<arm> PASS|FAIL|INVALID`, each decided by an event. The arms and their reds are below.

#pragma once

#include <windows.h>

namespace coop::dev::a1_drill {

// deep (#253): the host calls the self-calling lib_C::end and cancels the recursion at the 257th watched body; the gate must
// have named the loop. The game's own QuitGame then ENDS THE PROCESS, after the verdict. Host only. Red: a1_deep_red.
// fog, fogjoin (#266): the host starts a rolling fog, after the client is in or before it joins; the client's fog actor must
// hold the host's noise time, within kFogTimeTol, after its own roll over the FIRST host state. Reds: weather_fog_time_off
// (client; the only red of fogjoin), weather_fog_early_off (fog only, host: it announces before its time is rolled).
// travel (#257): each peer dispatches lib_C::loadLevel to a sub-level in turn: cancelled, session standing, player told.
// Red: sub_level_refuse_off. skin, skinjoin (#267): the host's skin announce meets the host's chat.skin_changes off at the
// join (held back), switched on live with the player's own ui.messages.skins off (held back), both on (shown); skinjoin adds a
// rejoin with the switch off again, and the client's LIFE n DONE line is the rig's rejoin marker. Red: hint_feed_ignore_choice
// (client).

// The drill's thread, spawned by the harness when the row is set; one per process, the role read from the config.
DWORD WINAPI Thread(LPVOID arg);

}  // namespace coop::dev::a1_drill
