// ui/settings_check_dialog.h -- the Settings file dialog: what the boot sweep of multivoid.ini
// (coop/config/config_review) found that the player can act on, said at the main menu, with its Tidy up button.
//
// It opens on the main menu's own tick, once per run of the game, so a popup opened at boot (the game version's) stands
// in front of it: the dialog kit shows dialogs in the order they are opened. The findings the player last answered are
// kept in the ini row settings_told as a hash, so the dialog returns only when the findings differ. A dialog a level
// travel took is not opened again in this run. Retired keys alone never open it.

#pragma once

#include <cstdint>

namespace ui::settings_check_dialog {

// The boot sweep has run: the next main-menu tick may check its findings. Any thread.
void Arm();

// Subscribes to the main menu's tick. Once, from the harness, at boot.
void Init();

// [dev] For the settings-check drill, game thread: the next main-menu tick checks again, as the run's first did.
void DevRecheck();

// [dev] How many checks have run (any thread).
uint32_t DevChecks();

}  // namespace ui::settings_check_dialog
