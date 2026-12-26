// coop/dev/skins_screen_red.h -- [dev] what the drill of the Skins screen (row skins_screen_drill) breaks, as the screen's
// own code reads it. The reds are read once per process; with the row off an ask costs one test. Honoured only in a
// process the test rig started, which carries the run's epoch, so a player's ini line alone breaks nothing.

#pragma once

#include <cstdint>

namespace coop::dev::skins_screen_red {

enum class Arm : uint8_t {
    None,
    NoNews,      // the screen does not hear the skin library
    NoFront,     // the screen does not hear the game's window come to the front
    EagerMark,   // the worn mark moves at the press of Wear, not at the body's answer
    EntryLast,   // the menu line is put at the end of the column
};

bool Is(Arm arm);

// Not a red, a step of the drill: the next press of Wear asks for a skin no install holds, which the body refuses.
void RefuseNextWear();
bool TakeRefusedWear();

}  // namespace coop::dev::skins_screen_red
