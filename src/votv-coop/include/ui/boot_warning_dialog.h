// ui/boot_warning_dialog.h -- the mod-install problem dialog (a native dialog, ui/native_dialog).
//
// The generic install-problem warning: Arm() shows it over whatever surface is up until the player answers OK. Its current
// feeder is server_browser_native's missing-donor warning ("the game updated and the mod needs a new release"). It needs no
// donor widget of the game's, which is the point: it is the one thing that must still be shown when the donors are missing.
//
// A DUPLICATE install does not come here: the loader's predecessor scan and boot's per-process mutex refuse the second
// instance outright, through a plain MessageBox, because a refused instance must never install the overlay.

#pragma once

#include <vector>

namespace ui::boot_warning_dialog {

// Show a warning, one message id per line (each a literal marked with L10N_MARK at the call, translated here). Any thread;
// the dialog waits for a viewport. A dialog taken away by a level travel unanswered is shown again.
void Arm(const std::vector<const char*>& lines);

}  // namespace ui::boot_warning_dialog
