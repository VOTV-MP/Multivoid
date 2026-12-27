// coop/dev/skins_convert_red.h -- [dev] what the drill of the tab "Convert a model" (row skins_convert_drill) breaks, as
// the code of the tab, of the Skins screen and of the Settings row reads it. Read once per process; with the row off an
// ask costs one test. Honoured only in a process the test rig started, which carries the run's epoch, so a player's ini
// line alone breaks nothing.

#pragma once

#include <cstdint>

namespace coop::dev::skins_convert_red {

enum class Arm : uint8_t {
    None,
    TListed,         // a model's textures' file gets a row of its own
    LostRows,        // leaving the screen empties the list
    StaleApply,      // a staged pick of Settings older than a change stays
    SilentRefusal,   // a model that was not made says no reason
};

bool Is(Arm arm);

}  // namespace coop::dev::skins_convert_red
