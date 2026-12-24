// ui/rights_seal_dialog.h -- the question a host is asked about rights made on another PC
// (coop/player_data/home_seal): at the main menu before he hosts, and on the Players page while the running
// session's are sealed out. "Use them" seals the server folder as this PC's and reads them; "Not now" leaves
// them out of force, and the next start asks again.

#pragma once

#include <functional>

namespace ui::rights_seal_dialog {

// Opens the question when the rights of the server this install hosts are sealed out, and not for being an
// old copy. `onTaken` runs when the dialog is taken away unanswered. Game thread.
void AskIfSealed(std::function<void()> onTaken = {});

}  // namespace ui::rights_seal_dialog
