// coop/dev/backup_skin_drill_detail.h -- [dev] the checks of the backup skin's drill (backup_skin_drill_judge.cpp).
// Each answers "" when it holds, else "FAIL <why>" or "INVALID <why>", the form a guest answers the host with. A slot
// of -1 is this machine's own player. Called from the drill thread.

#pragma once

#include "coop/net/skin_record.h"

#include <string>

namespace coop::dev::backup_skin_drill {

// The record of a player who picked `pick`: a shipped skin is its own, a pak goes behind `backup`.
coop::net::SkinRecord RecordOf(const std::string& pick, const char* backup);

// Waits for the decided record of `slot` to differ from `was`, then holds it to `want`.
std::string Arrives(int slot, const coop::net::SkinRecord& was, const coop::net::SkinRecord& want);

// The mesh on the body of `slot` is `skin`'s.
std::string Wears(int slot, const std::string& skin);

// What a card of the Players page says.
struct Card {
    std::string worn;   // the row "Skin"
    std::string shown;  // the skin of the card's picture
    bool notHere = false;
};

// The pause menu opened as a player does, its Players page, the card of `slot` picked and held to `want`; then the menu
// closed. `shot`, when given, names a picture taken with the card up.
std::string PageSays(int slot, const Card& want, const wchar_t* shot);

}  // namespace coop::dev::backup_skin_drill
