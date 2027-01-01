// coop/interactables/sat_console_box.h -- the box before a SAT console answers this machine's own player alone.
//
// Every panel shows the one terminal of its machine. A panel's updName box points that terminal at its own dish, or at
// ROOT, when a mainPlayer_C steps in, so the corner names the console a player walks up to. A puppet is a mainPlayer_C
// too: another player at any console renamed the terminal this player was reading. Here a puppet's steps in and out are
// refused, and this player's own step in also makes the panel the one the terminal shows (sat_console_screen), so the name
// and the lines are one console's before its first use. Nothing crosses the wire: each machine reads its own box.
#pragma once

#include <cstdint>
#include <string>

namespace coop::net { class Session; }

namespace coop::sat_console_box {

// Keeps the session; watches the box's two events once. Game thread.
void Install(coop::net::Session* session);

// [dev] What the drill reads: the steps in of puppets and of this player, whatever was done with them, and the panel this
// player stepped up to last.
struct Counts {
    uint32_t     puppetSteps = 0;
    uint32_t     ownSteps = 0;
    std::wstring ownPanel;
};
const Counts& Read();

}  // namespace coop::sat_console_box
