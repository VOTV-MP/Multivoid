// ui/rights_seal_dialog.h -- the question a host is asked about rights that are not marked as made on this PC
// (coop/player_data/home_seal): at the main menu before he hosts, and on the Players page while he hosts. "Use
// them" seals the server folder as this PC's and reads them; "Not now" leaves them as they are, and the next
// start asks again.

#pragma once

#include <functional>

namespace ui::rights_seal_dialog {

// Opens the question when the rights of the server `net.server` names are sealed out, and not for being an
// old copy. `onTaken` runs when the dialog is taken away unanswered. Game thread.
void AskIfSealed(std::function<void()> onTaken = {});

// The same for the server folder the running session hosts, whatever `net.server` says by now. Game thread.
void AskIfHostedSealed();

}  // namespace ui::rights_seal_dialog
