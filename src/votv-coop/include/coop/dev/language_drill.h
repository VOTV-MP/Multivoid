// coop/dev/language_drill.h -- [dev] the drill of the game's own language, ending on `rig: VERDICT language-drill`.
//
// Ini language_drill=<arm> (VOTVCOOP_LANGUAGE_DRILL); the arms are told in the row's own help. All but live:pause run on
// one peer at the main menu, no session; live:pause runs in a hosted world (mp.py menudrill --host-world). An arm that
// presses needs drill_cursor=1. The live arms compare the standing surfaces' words with the catalogue in use after each
// pick; their red is l10n_live_red. PASS at the last read, FAIL at the first wrong word, INVALID when it could not measure.
//
// The drill does NOT restore the settings file. A pick is the game's own, written to the file the engine's
// GameUserSettingsINI= switch names; the rig gives each install one. Without the switch it is the GameUserSettings.ini
// every install on the machine shares with the player's own game: copy it before the first pick, put it back after the last.
#pragma once

namespace coop::dev::language_drill {

// Once per pump frame tail: steps the drill. A latched read with the row empty. Game thread.
void OnFrameTail();

// A session milestone (rig_ready.h): live:pause starts after `hosting`.
void OnMilestone(const char* milestone);

}  // namespace coop::dev::language_drill
