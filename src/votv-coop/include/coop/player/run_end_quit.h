// coop/player/run_end_quit.h -- a run the game ends by closing itself. Besides the menu travel (coop/player/run_end_travel)
// some creatures and things end the player's run through lib_C::End, which calls QuitGame, or through QuitGame itself. In a
// session with others, each ending listed in the .cpp is refused: the player it caught is revived, as after a refused menu
// travel, and its author is then ended (a creature destroyed, the locker looker switched off), since the ending left it
// standing on the player, ready to end the run again. A super physgun where the game's mode has no weapons asks the same
// end from its begin play: it is refused too and the gun removed, with a line in the chat.
//
// Every other end goes on, and that is the rule, not a list of names: the player's own quit, the game's checks of its own
// state, the wisps' (coop/creatures/wisp_touch) and the black orb's (coop/creatures/orb_authority). A host with nobody
// else in the session (coop/net/host_alone) gets the game's own end in every case. A visited map's end is the visit's
// (coop/player/level_visit), asked first.
//
// This module holds the one watch on lib_C::End; QuitGame is level_visit's hook, whose judge is Refuse. One of the game's two
// NewBlueprint5 classes (objects/misc) clears the screen before it asks for its end, so it is answered one step earlier, at
// its ReceiveTick. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::player::run_end_quit {

// Cache the session and register the watches on lib_C::End and on that walker's tick. One attempt, the outcome said once;
// the session is taken on every call.
void Install(coop::net::Session* session);

// `author` asks the game to close itself, `via` the call for the log. True: a listed ending that is refused, so the call
// must not run; the revive is owed, once for the End and the QuitGame of one ending.
bool Refuse(void* author, const wchar_t* via);

// [dev] The drill's eye: told of each ending answered (`refused`, once an ending) and of each other ask of the game to
// close itself. True for one of the latter cuts it, so a drill can see what was decided without losing the game. One
// listener; null clears. Game thread.
using DrillView = bool (*)(void* author, bool refused);
void SetDrillView(DrillView view);

}  // namespace coop::player::run_end_quit
