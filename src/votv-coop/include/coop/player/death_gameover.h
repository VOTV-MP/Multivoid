// coop/player/death_gameover.h -- the game-over text sequence as coop/player/death_revive waits on it.
//
// The Bad Sun's kill and the Evil's spawn gameover_C beside the death chain. It types its message on its own screen
// (ui_gameoverscreen_C, a viewport layer above the HUD), then asks to travel to the menu. The death chain's own travel
// comes first, at about +10 s, while the text still types: a revive there stands the player up behind that screen, able
// to move and seeing only black. So while a sequence stands the revive waits for the sequence's own travel.
//
// Whether one stands is taken from the engine's announcements, never read on a clock: a birth from the object index's
// create listener, an end from the actor's end of play (or its purge, for one that never began play). Sequences that
// stood before the watch began are listed once, when the class is first there.

#pragma once

#include <cstdint>

namespace coop::death_revive::gameover {

// The listener, the end-of-play sink and the class lookup: idempotent, and the class is asked again when the class set
// moves. Game thread, every pump tick (the class lookup is a version compare once the class is found).
void Tick();

// A sequence has been born and has not ended in this world. Game thread.
bool Stands();

// Sequences born since the process began (the death drill's evidence that a death ran one). Game thread.
uint32_t Births();

// The death drill's red arm (death_gameover_off): the revive neither waits for a sequence nor takes its screen down.
bool Off();

}  // namespace coop::death_revive::gameover
