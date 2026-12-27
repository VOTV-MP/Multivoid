// coop/dev/data_place_red.h -- [dev] what the drill of the chosen folder (row data_place_drill) breaks, as the code it
// breaks reads it. Read once per process; with the row off an ask costs one test. Honoured only in a process the test
// rig started, which carries the run's epoch, so a player's ini line alone breaks nothing.

#pragma once

#include <cstdint>

namespace coop::dev::data_place_red {

enum class Arm : uint8_t {
    None,
    NoRefusal,   // a start whose folder is away is not refused
    StaleValue,  // the folder row does not read what is ordered for the next start
};

bool Is(Arm arm);

}  // namespace coop::dev::data_place_red
