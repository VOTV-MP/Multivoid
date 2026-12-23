// ui/pause_players/pause_players_records.h -- the host's tabs of the Players page and the two record lists behind them: Seen
// before (coop::seen_players, without whoever is playing) and Banned (coop::ban_list). A row is picked by its player id, a pick
// per tab, and the right panel tells about it. A ban and an unban go out as typed command lines, through the band
// (pause_players.h, AskBan and SubmitUnban). The rows are read when Redraw is told: the page's open and the two stores'
// observers, which the page's edges register. Game thread only.

#pragma once

namespace ui::pause_players::records {

enum class Tab { Playing, Seen, Banned };

// The three tabs into `column`, above what they choose between; `chosen` is told of a press.
bool BuildStrip(void* column, void* donorBtn, void (*chosen)(Tab tab));
// The records box into `column`, collapsed: the list in the game's bar (cloned from `barDonor`), the action buttons, the count
// line and the ban file's note.
bool BuildBox(void* column, void* barDonor, void* donorBtn);
// The right panel's box into `cell`, collapsed until a record is picked; `donorBtn` for the rights block's buttons.
bool BuildPanel(void* cell, void* donorBtn);
// The widgets died with their menu: drops every pointer and event row. Idempotent.
void Forget();

// Reads the seen registry and the ban list again, drops a pick whose id left its list and repaints what the shown tab draws.
void Redraw();
// Tab `tab` is chosen: the strip is painted and, for a record tab, its list is shown from the top with its box and panel.
void Show(Tab tab);
// The page's close: Playing, with nothing picked.
void Reset();
// [dev] The strip the tabs stand in, for the drill's rects; null before BuildStrip.
void* StripNow();
void* BoxNow();   // the record lists' box

}  // namespace ui::pause_players::records
