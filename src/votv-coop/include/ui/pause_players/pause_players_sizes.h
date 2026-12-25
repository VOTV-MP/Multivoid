// ui/pause_players/pause_players_sizes.h -- the Players page's sizes, in Slate units at 1080p. The host's page is taller than a
// guest's: it holds the tabs over its lists. Its Playing list is two cards shorter, one for the tabs and one for the lines
// only a host has under it (the code, the password, the port).

#pragma once

namespace ui::pause_players::sizes {

inline constexpr float kPanelW = 600.f;         // the list panel and the right panel
inline constexpr float kGuestPanelH = 700.f;    // the save window's height
inline constexpr float kHostPanelH = 760.f;
inline constexpr float kRingPx = 2.f;           // the flat frame's inset, where the game's frame is not to be had
inline constexpr float kCardH = 64.f;           // a card of the Playing list
inline constexpr int   kGuestCards = 7;         // the cards a guest's list shows whole
inline constexpr int   kHostCards = 5;          // and the host's
inline constexpr float kRecordRowH = 48.f;      // a row of the Seen before and Banned lists
inline constexpr float kRecordListH = 528.f;    // and their height, eleven rows: the lines under the list fit in the panel
inline constexpr float kActionH = 36.f;         // an action button under a list
inline constexpr float kLineInsetPx = 8.f;      // a line of text off the frame at its sides
inline constexpr float kActionGapPx = 6.f;      // between two of them, and above a row of them

}  // namespace ui::pause_players::sizes
