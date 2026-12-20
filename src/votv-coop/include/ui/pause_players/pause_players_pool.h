// ui/pause_players/pause_players_pool.h -- the Players page's list, virtualized. A ScrollBox holds one SizeBox of `rows x 64` over a
// CanvasPanel; on it sit kEntries card widgets (the rows that fit the list, 7, plus 2), each a Button at `rank x 64`, so a
// hundred rows cost the widgets of nine. A card is bound to the row it shows by rank: the entry of rank r is r % kEntries,
// so a scroll step rebinds only the entries whose row changed. The card's look is the game's save-slot card: a 64 px picture,
// the nick in its colour, a link and mic line, the ping at the right, the picked card in RowSel.
//
// Presses reach the page through the three handlers it passes at Build; the pool maps a button back to the rank it shows now.
// Game thread only.

#pragma once

#include "ue_wrap/engine/widget_click.h"

#include <string>

namespace ui::pause_players::pool {

inline constexpr float kCardH = 64.f;
inline constexpr int   kVisible = 7;                 // rows the list shows whole: 448 / 64
inline constexpr float kListH = kVisible * kCardH;
inline constexpr int   kEntries = kVisible + 2;

struct Handlers {
    ue_wrap::widget_click::Handler clicked = nullptr;
    ue_wrap::widget_click::Handler hovered = nullptr;
    ue_wrap::widget_click::Handler unhovered = nullptr;
    ue_wrap::widget_click::Handler scrolled = nullptr;
};

// Builds the list into `column`, the panel's vertical box: the 448 high box, the scroll box wearing the game's bar (cloned
// from `barDonor`), the sizer, the canvas and the entries, every card collapsed. The card body brush is the kit's, so
// NS::SetCardBodyDonor has run. False when a widget did not spawn; the pool is left forgotten.
bool Build(void* column, void* barDonor);

// Binds each card's click, hover and unhover and the scroll box's scroll to the page's handlers. False, said, at the first
// refused bind (a drill FAILs on it).
bool BindEvents(const Handlers& handlers);

// The widgets died with their menu: drops every pointer and the event rows. Idempotent.
void Forget();
bool Built();

// The model's count or ranking changed: the sizer takes `count x 64`, the scroll offset clamps, and every entry in the window
// is rebound. Cheap: at most kEntries binds.
void Refresh();

// One entry's row changed in place: rebinds the entry showing `rank`, if it is in the window.
void RebindRank(int rank);

// Rebinds the cards that show the avatar for a skin whose picture has since turned Ready.
void RebindSkinsReady();

// The scroll box's own event: `offset` is the new offset in Slate units. Rebinds only the entries whose shown row changed.
void OnScrolled(float offset);

// The pick or the hover moved: repaints the cards' backgrounds and label colours. Cheap, no widget is rebuilt.
void RepaintAll();

// The rank the card behind `button` shows now (-1 for a widget that is not a card) and, for a drill that posts a press, the
// reverse: a card's button by the rank it shows (null when that rank is not in the window).
int   RankOfButton(void* button);
void* ButtonOfRank(int rank);

// The hover is a card's: set by the handlers, read by the repaint.
void SetHover(void* button, bool on);

// How many card widgets exist (a drill's structural check: at most kEntries) and the first rank of the window.
int LiveCards();
int FirstRank();

// [dev] The unpooled red arm: every row is given its own card widget instead of the window's nine. The structural count
// then reads the model's, which is what the drill's perf arm must catch. Set before Build.
void DevSetUnpooled(bool on);

// [dev] The list scrolled as a wheel step does: the box's offset set and the window rebound. True when the window moved.
bool DevScrollTo(float offset);
// [dev] The mic word of the card showing `rank`, as its text block holds it; empty when no card shows that rank.
std::wstring MicTextOfRank(int rank);

}  // namespace ui::pause_players::pool
