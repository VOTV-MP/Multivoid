// coop/dev/backup_skin_red.h -- [dev] the red arms of the backup skin's drill (the backup_skin_drill_red row), as the
// product code reads them. Read once per process; with the row at none an ask costs one test. An arm is honoured only
// in a process the test rig started, which carries the run's epoch, so a player's ini line alone breaks nothing.

#pragma once

#include <cstdint>

namespace coop::dev::backup_skin_red {

enum class Arm : uint8_t {
    None,
    NoBackup,    // another player's body ignores the backup
    NoConverge,  // no pak name is asked, so no body and no page learns it is not here
    OldWalk,     // the roster row's mute bit is looked for behind the record as behind a name
};

bool Is(Arm arm);

}  // namespace coop::dev::backup_skin_red
