// ui/host_tools/spawn_menu_tools.h -- the switch that puts the game's spawn menu on its own key in a mode where the game
// does not open it. The key's events run in every mode; outside Sandbox the game's block returns early, so with the
// switch on a press opens the menu (ue_wrap/engine/spawn_menu) and the release closes it as the game's own release does:
// not while an interface of the game is up, nor after a click into the search box or a tool's parameters; nor under the
// pause menu or a modal of ours. So it is a hold, as in Sandbox. The switch is offered where the mode was read and gives
// no menu of its own: to the host or a solo player, and to a guest while the host gives him the Sandbox menu. Off by
// default, not kept between launches, off again when this player joins a game or leaves one. A guest's switch also goes
// off with his right.
// The host's or a solo player's switch keeps its value over worlds, until a session ends: intended.
//
// The menu also closes at the pause menu, a world change, the switch off and the right going; under the pause menu, an
// interface of the game or a modal of ours only the widget goes and the input stays with its owner. A death and a lost
// window focus have no seam of ours: the menu then behaves as the game's own does in Sandbox, and the next tap of the
// key closes it.

#pragma once

namespace ui::host_tools::spawn_menu_tools {

// Once, at boot: listens to the pause menu, the session's end and the right going.
void Install();

// Whether the switch is offered now: the running world's mode was read and does not let its players cheat, and this
// player holds the Sandbox menu. An unread mode offers nothing. Game thread.
bool OfferedNow();

// What the Tools window draws. Any thread: the answer is the last one read on the game thread, and asking refreshes it at most
// twice a second.
struct Panel {
    bool offered = false;
    bool on = false;
    char key[32] = {};   // the key the game binds to the menu, as the game names it; empty when unread
};
Panel Read();

// Turn the switch on or off. Any thread; it takes effect on the game thread. On is refused where it is not offered.
void SetSwitch(bool on);

// This player is joining a game: the switch goes off. Any thread.
void OnJoinStart();

}  // namespace ui::host_tools::spawn_menu_tools
