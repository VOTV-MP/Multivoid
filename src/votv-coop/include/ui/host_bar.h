// ui/host_bar.h -- the "Host this game (multiplayer)" bar on the game's own Start game screen.
//
// Hosting is the game's own Play (coop/session/host_intent), so the way in is the game's own slot screen: one full-width bar
// above its buttons, so the player picks a save as always and then asks to host it. The bar is a button of the game's look in
// the buttons' band (CanvasPanel_243 of ui_saveSlots_C), and the band grows upward to hold it; the grid and the save list keep
// their size. Only the MAIN MENU's slot screen gets one: every level builds a menu of its own with a slot screen (the pause
// menu's), and the game itself tells the main menu by its level name, "menu". A click with a save selected opens the session
// window (ui/host_session_settings); with none it says so on the game's hint feed and does nothing else.
// Game thread only.

#pragma once

namespace ui::host_bar {

// Adopts `menu`'s slot screen (its `umg_saveSlots`) once per menu instance: builds the bar, binds its click and makes room for
// it. A no-op while the bar stands in this menu's screen, and outside the main menu level. False while it is not in place yet
// (the screen's widgets are not built); the menu tick asks again, throttled.
bool Install(void* menu);

// True when the bar stands in `menu`'s slot screen.
bool Placed(void* menu);

// The mod's language changed (coop/language): the standing bar says its words anew.
void OnLanguageChanged();

// The bar, or null when none stands: for a drill that presses it as a player does.
void* Button();

// The menu is gone (the class left): everything held is dropped.
void Forget();

}  // namespace ui::host_bar
