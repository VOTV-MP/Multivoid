// coop/dev/language_drill.h -- [dev] the drill of the game's own language, read and picked at the main menu.
//
// Ini language_drill=read[:<catalogue>][+pick:<tag>[:line|:noline]], or the pick alone (VOTVCOOP_LANGUAGE_DRILL), one peer
// at the main menu, no session. read: the values of coop/dev/language_probe and the [Internationalization] section of
// GameUserSettings.ini, both in the verdict line; a catalogue named ("none" for English) must be the mod's. pick
// (drill_cursor=1): presses the main menu's Settings, the screen's language button and the slot of <tag> with posted mouse
// messages (coop/dev/posted_click), waits for the game's language to change and reads all of it again; :line wants the
// mod's line about a restart (ui/language_notice) as a row of the game's hint feed, :noline wants none.
// `rig: VERDICT language-drill`: PASS with the values; FAIL when the mod's catalogue or its line is not what was wanted, or
// a press the game handled opened no page or left another language than the one picked; INVALID when it could not
// measure.
//
// The drill does NOT restore GameUserSettings.ini. A pick is the game's own, written to
// %LOCALAPPDATA%\VotV\Saved\Config\WindowsNoEditor\GameUserSettings.ini, which every install on the machine shares with
// the player's own game: whoever runs it copies that file before the first pick and puts the copy back after the last.
// Picking the old language back writes the keys, it does not take them out.
#pragma once

namespace coop::dev::language_drill {

// Once per pump frame tail: steps the drill. A latched read with the row empty. Game thread.
void OnFrameTail();

}  // namespace coop::dev::language_drill
