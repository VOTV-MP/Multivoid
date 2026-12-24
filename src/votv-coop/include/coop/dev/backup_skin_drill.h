// coop/dev/backup_skin_drill.h -- [dev] the drill of the backup skin (the backup_skin_drill row): a player wears a pak
// the others lack, and they see the shipped skin they chose. What a body wears is read from the mesh on it by its asset
// path, and the Players page's card from its widgets. The steps are in backup_skin_drill.cpp, the checks in
// backup_skin_drill_judge.cpp.

#pragma once

#include <windows.h>

namespace coop::dev::backup_skin_drill {

// At boot, before the player's skin is read: puts back what an earlier run of the drill left in the settings, then,
// with the row not off, keeps what they hold and writes the drill's pick and backup over them.
void StageAtBoot();

// The drill thread, spawned while the row is not off.
DWORD WINAPI Thread(LPVOID);

}  // namespace coop::dev::backup_skin_drill
