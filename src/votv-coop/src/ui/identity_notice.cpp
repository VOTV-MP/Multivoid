// ui/identity_notice.cpp -- see ui/identity_notice.h.

#include "ui/identity_notice.h"

#include "l10n/l10n.h"
#include "ue_wrap/core/game_thread.h"
#include "ui/boot_warning_dialog.h"

namespace ui::identity_notice {

void Tell() {
    ue_wrap::game_thread::Post([] {
        ui::boot_warning_dialog::Arm({L10N_MARK(
            "Your player key could not be read, so hosts see you as a new player this time. Restart the game. If "
            "this stays, the file multivoid_identity.key in the game's SaveGames\\multivoid folder cannot be opened "
            "by this Windows account.")});
    });
}

}  // namespace ui::identity_notice
