// ui/boot_warning_dialog.h -- the warning a start owes the player (a native dialog, ui/native_dialog).
//
// Arm() shows it over whatever surface is up until the player answers OK: server_browser_native's missing-donor warning ("the
// game updated and the mod needs a new release") under the install-problem title, and ui/identity_notice's player-key
// warning under its own. It needs no donor widget of the game's, which is the point: it is the one thing that must still be
// shown when the donors are missing.
//
// A DUPLICATE install does not come here: the loader's predecessor scan and boot's per-process mutex refuse the second
// instance outright, through a plain MessageBox, because a refused instance must never install anything.

#pragma once

#include <vector>

namespace ui::boot_warning_dialog {

// Show a warning, one message id per line (each a literal marked with L10N_MARK at the call, translated here). Any thread;
// the dialog waits for a viewport. A dialog taken away by a level travel unanswered is shown again. `title` is a marked
// message id too, "Mod install problem" when null. A later warning with the same `tag` replaces the earlier one, so a
// warning about something else brings its own title and tag (ui/identity_notice).
void Arm(const std::vector<const char*>& lines, const char* title = nullptr, const char* tag = "boot_warning");

}  // namespace ui::boot_warning_dialog
