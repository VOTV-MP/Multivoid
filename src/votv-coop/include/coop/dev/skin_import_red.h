// coop/dev/skin_import_red.h -- [dev] the red arms of the skin import drill (row skin_import_drill), as the product code
// reads them. Read once per process; with the row off an ask costs one test. Honoured only in a process the test rig
// started, which carries the run's epoch, so a player's ini line alone breaks nothing.

#pragma once

#include <cstdint>

namespace coop::dev::skin_import_red {

enum class Arm : uint8_t {
    None,
    NoHeld,       // the folder is not looked through for the same bytes before a file is written
    KeepOld,      // a rename leaves the old files
    BlindDelete,  // a file is removed without being hashed again
    NoNews,       // the skin library never says its list changed
    NoOrder,      // orders run beside each other, and a rename does not look for its new file before the old ones go
};

bool Is(Arm arm);

}  // namespace coop::dev::skin_import_red
