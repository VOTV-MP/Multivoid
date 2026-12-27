// coop/player/run_end_quit.h -- a run the game ends by closing itself. Besides the menu travel (coop/player/run_end_travel)
// some creatures end the player's run through lib_C::End, which calls QuitGame, or through QuitGame itself. In a session
// that took a guest out of it, and everyone when it was the host's game. Each ending listed in the .cpp is refused and
// answered with the revive, as a refused menu travel is, and its author is then ended: a creature is destroyed and the
// locker looker switched off, since the ending left it standing on the player, ready to end the run again.
//
// The list is closed on purpose. The game closes itself for other reasons too: from its menus, when the player asks, and
// from its checks of its own state (an actor born without the mark its spawner sets, moved borders, a changed player), and
// all of those go on. So do the white and the black wisp's, which coop/creatures/wisp_touch answers; the black orb's is
// coop/creatures/orb_authority's.
//
// lib_C::End is watched here; QuitGame is coop/player/level_visit's hook, which asks Refuse. Game thread.

#pragma once

namespace coop::player::run_end_quit {

// Register the watch on lib_C::End. One attempt, the outcome said once.
void Install();

// `author` asks the game to close itself, `via` the call for the log. True: a listed ending in a session that can revive,
// so the call must not run; the revive is owed, once for the End and the QuitGame of one ending.
bool Refuse(void* author, const wchar_t* via);

// The endings refused since the game started, each counted once. For the drill.
unsigned long long EndingsRefused();

}  // namespace coop::player::run_end_quit
