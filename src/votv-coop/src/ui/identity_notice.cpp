// ui/identity_notice.cpp -- see ui/identity_notice.h.

#include "ui/identity_notice.h"

#include "l10n/l10n.h"
#include "ue_wrap/core/game_thread.h"
#include "ui/boot_warning_dialog.h"

namespace ui::identity_notice {

namespace {

// The message of each case, a whole sentence per folder so a translation can inflect it.
const char* Message(bool unsaved, bool inModFolder) {
    if (unsaved && inModFolder)
        return L10N_MARK(
            "Your player key could not be saved, so you will be a new player at the next start. Check that the disk is "
            "not full and that the mod's own folder can be written.");
    if (unsaved)
        return L10N_MARK(
            "Your player key could not be saved, so you will be a new player at the next start. Check that the disk is "
            "not full and that SaveGames\\multivoid can be written.");
    if (inModFolder)
        return L10N_MARK(
            "Your player key could not be read, so hosts see you as a new player this time. Restart the game. If this "
            "stays, this Windows account cannot open the file multivoid_identity.key in the mod's own folder. Keep that "
            "file: it is your player.");
    return L10N_MARK(
        "Your player key could not be read, so hosts see you as a new player this time. Restart the game. If this "
        "stays, this Windows account cannot open the file multivoid_identity.key in SaveGames\\multivoid. Keep that "
        "file: it is your player.");
}

}  // namespace

void Tell(bool unsaved, bool inModFolder) {
    const char* message = Message(unsaved, inModFolder);
    ue_wrap::game_thread::Post(
        [message] { ui::boot_warning_dialog::Arm({message}, L10N_MARK("Player key"), "player_key"); });
}

}  // namespace ui::identity_notice
