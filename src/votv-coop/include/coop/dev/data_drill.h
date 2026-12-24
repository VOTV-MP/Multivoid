// coop/dev/data_drill.h -- [dev] the drill of where the mod's settings, bans and rights live: at the main menu it
// prints each dialog of that module and presses the button its row names, and in a hosted world it prints what is
// in force for made-up players. Its rows and its two red arms are read from the environment alone: a line in
// multivoid.ini arms nothing, so a file pasted from somewhere can neither press a dialog nor weaken the seal.

#pragma once

namespace coop::dev::data_drill {

// The two red arms, asked once, before the settings are read: nothing is taken over from the mod's folder; no
// server folder is judged for where its rights were made.
bool SkipsTakingOver();
bool SkipsSealJudging();

// Starts the drill's thread when its row is set, else nothing. `atMenu`: the launch stays at the main menu; else
// it hosts a world.
void Spawn(bool atMenu);

}  // namespace coop::dev::data_drill
