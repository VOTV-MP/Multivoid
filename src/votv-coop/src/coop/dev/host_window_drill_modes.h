// coop/dev/host_window_drill_modes.h -- the mode arms of the hosting window's drill: the private half of
// coop/dev/host_window_drill (co-located, not in include/), split from it for size. It sets the New game page to the mode
// the arm names, or finds the pill a click is to press, and keeps what the world must run under; the drill keeps the steps,
// the presses and the verdicts. Game thread.

#pragma once

#include <string>

namespace coop::dev::host_window_drill::modes {

// How the mode of the world is chosen.
enum class Kind {
    BootOrdinal,   // `mode_boot_<n>`: the ordinal in the arm's name, set without a click
    Sandbox,       // Sandbox, set without a click, with its map chosen too
    Click,         // the first pill the game lets be chosen, pressed by a click
    Default        // the mode the page opens on (Story), named and left as it is: the arm judges something else
};

// What the drill presses next.
enum class Opening { Invalid, Pill, ConnDirect };

// Names the world, then sets the page for `kind`. `Invalid` carries `why`.
Opening Open(Kind kind, std::string& why);

// The ordinal the window is set to and the world must run under, or -1 before Open.
int Want();
// For Sandbox, the map the window is set to, which the level must be; empty otherwise.
const std::string& Map();

// After the click on the pill: true when the window chose Want(). Logs what the click chose.
bool PillChose();

}  // namespace coop::dev::host_window_drill::modes
