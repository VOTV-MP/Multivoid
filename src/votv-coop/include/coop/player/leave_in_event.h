// coop/player/leave_in_event.h -- the pause menu's Main Menu and Exit work during an event while others are in the session.
//
// The menu (ui_menu_C) asks lib_C::getEvent before those two buttons act, and on true they do nothing. getEvent is
// `activeEvents > 0` (or the camera far outside the map): a creature, a story event, a video camera recording
// (coop/player/vidcam_hint). In single player an event ends in minutes; in a session Main Menu is how a player leaves,
// and a client's count holds the host world's events too, so he could not leave until every one of them ended.
//
// In a session in a gameplay world, the getEvent the two buttons ask (the menu's ubergraph, the only frame of the menu
// that asks it outside enterPause) is refused at the script-body gate with its out parameter false. The travel the
// button makes is the menu's own quit, which coop/player/run_end_travel lets through and ends the session at. Save,
// the blur and the pause keep the game's answer. Solo, and for a host with nobody seated or knocking
// (coop/net/host_alone), every call runs: that player's leaving strands nobody, and the mod opens nothing the game
// gates. Gameplay layer: the engine only through the gate and reflection.

#pragma once

namespace coop::net { class Session; }

namespace coop::player::leave_in_event {

// Cache the session, register the watch on lib_C::getEvent, and watch the menu's and the library's classes, which are
// new objects with each level: a class_ready group on each reads from the listing and drops it at its unlisting. Idempotent.
// Game thread.
void Install(coop::net::Session* session);

// How many of the two buttons' asks a host alone has left to the game's own answer, this process. For a drill. Game
// thread.
unsigned GameAnswersKept();

}  // namespace coop::player::leave_in_event
