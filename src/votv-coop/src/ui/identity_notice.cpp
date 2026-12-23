// ui/identity_notice.cpp -- see ui/identity_notice.h.

#include "ui/identity_notice.h"

#include "l10n/l10n.h"
#include "ue_wrap/core/game_thread.h"
#include "ui/boot_warning_dialog.h"

namespace ui::identity_notice {

namespace {

using coop::net::peer_identity::KeyPlace;

// The message of each case, a whole sentence per cause so a translation can inflect it.
const char* Message(bool unsaved, KeyPlace where) {
    if (unsaved && where == KeyPlace::ModFolder)
        return L10N_MARK(
            "Your player key could not be saved, so you will be a new player at the next start. Check that the disk is "
            "not full and that the mod's own folder can be written.");
    if (unsaved)
        return L10N_MARK(
            "Your player key could not be saved, so you will be a new player at the next start. Check that the disk is "
            "not full and that SaveGames\\multivoid can be written.");
    if (where == KeyPlace::Lock)
        return L10N_MARK(
            "Another game was starting with the same player key at that moment, so hosts see you as a new player this "
            "time. Restart the game. Nothing is wrong with your key file.");
    if (where == KeyPlace::AccountFile)
        return L10N_MARK(
            "Your player key could not be read, so hosts see you as a new player this time. Restart the game. If this "
            "stays, your Windows account's own key file in the mod's own folder cannot be opened. Keep that file: it is "
            "your player.");
    if (where == KeyPlace::ModFolder)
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

void Tell(bool unsaved, coop::net::peer_identity::KeyPlace where) {
    const char* message = Message(unsaved, where);
    ue_wrap::game_thread::Post(
        [message] { ui::boot_warning_dialog::Arm({message}, L10N_MARK("Player key"), "player_key"); });
}

}  // namespace ui::identity_notice
