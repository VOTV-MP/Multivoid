// ui/pause_players/pause_players_pool.h -- the Players page's cards, the rows of a windowed list (ui/native_row_list): the
// rows that fit the list plus 2, so a hundred players cost the widgets of nine at most. A card is the game's save-slot card:
// a 64 px picture, the nick in its colour, a link and mic line, the ping at the right, the picked card in RowSel.
//
// The list carries the scroll, the hover and the events; a press reaches the page through the handler it passes at Build.
// Game thread only.

#pragma once

#include "ui/native_row_list.h"

#include <string>

namespace ui::pause_players::pool {

// A card was pressed: the rank it showed.
using ClickHandler = void (*)(int rank);

// Builds the list into `column`, a vertical box, `cards` cards high (ui/pause_players/pause_players_sizes.h), wearing the
// game's bar (cloned from `barDonor`), every card collapsed and its events bound. The card body brush is the kit's, so
// NS::SetCardBodyDonor has run. False when a widget did not spawn or a bind was refused; the list is left forgotten.
bool Build(void* column, void* barDonor, ClickHandler onClick, int cards);

// The widgets died with their menu: drops every pointer and the event rows. Idempotent.
void Forget();

// The list the cards stand in: what the page refreshes, repaints and asks a card's button of.
ui::native_row_list::List& RowList();

// Rebinds the cards that show the avatar for a skin whose picture has since turned Ready.
void RebindSkinsReady();

// [dev] The mic word of the card showing `rank`, as its text block holds it; empty when no card shows that rank.
std::wstring MicTextOfRank(int rank);

// [dev] The text of the mark beside the name on the card showing `rank` ("Host", "Moderator" or empty), read back from
// its widget; empty outside the window.
std::wstring CardMarkNow(int rank);

// [dev] The texture the image of the card showing `rank` holds; null outside the window.
void* CardPictureNow(int rank);

}  // namespace ui::pause_players::pool
