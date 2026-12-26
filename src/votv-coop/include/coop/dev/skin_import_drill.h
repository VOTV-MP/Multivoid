// coop/dev/skin_import_drill.h -- [dev] the drill of a model file made into a skin of the player's folder
// (coop/skin_import), at the main menu in one game with no session: an import, the same import again, the skin worn and
// its whole figure drawn, a rename while worn and to the same name, a broken file removed, a file swapped by hand and
// then a worn skin removed, a worn file gone, two renames given in one go that trade titles. The model is the
// converter's formula model in a temporary folder. In the skins folder the drill writes under titles beginning
// `mvdrill_` and takes out those files alone. Verdict 'rig: VERDICT skin-import PASS|FAIL|INVALID'.

#pragma once

#include <windows.h>

namespace coop::dev::skin_import_drill {

// Before the player's skin is read at boot: the settings are remembered, a shipped pick and backup set, an earlier
// run's files taken out, and the skin library's news counted.
void StageAtBoot();

DWORD WINAPI Thread(LPVOID);

}  // namespace coop::dev::skin_import_drill
