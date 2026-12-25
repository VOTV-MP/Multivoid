// ue_wrap/engine/ui_menu.h -- the game's ui_menu_C widget: the one class both the main menu and the pause
// menu are built from (isPause tells them apart). The engine-wrapper layer (principle 7): the class's
// function row, its tick function, the isPause bit and the gamemode's reference to the live menu, with no
// gameplay, network or coop state. What the mod does on the menu (the Join a game button, the Save button's
// grey-out, the death-flee bypass) lives in the callers.
//
// Everything here is the game thread's, and a miss is never cached: the class may not be loaded yet, and the
// caller asks again.

#pragma once

#include <cstdint>

namespace ue_wrap::facts { class Function; }

namespace ue_wrap::ui_menu {

// The one fact row of ui_menu_C::Tick(FGeometry, float), which the engine dispatches through ProcessEvent
// while the menu is visible. Observers register with `facts::Resolve(TickRow())`, or `ResolveOn` where the
// class is already in hand.
const facts::Function& TickRow();

// The resolved ui_menu_C::Tick UFunction*, or null while the class is not loaded or lacks it. Resolved at the
// first ask and cached; asked again while null. Used as the release condition of
// game_thread::SetTransparentBypassUntil: the first time it dispatches, the menu world is up.
void* TickFn();

// Resolve the byte offset and bit mask of the packed `isPause` bool on `menuCls` once; a miss is latched and
// not repeated. True when the bit can be read.
bool ResolveIsPause(void* menuCls);

// The resolved isPause byte offset, or -1.
int32_t IsPauseOffset();

// The ui_menu_C that mainGamemode_C::pause_mainMenu holds, live: the game's own reference to its menu widget.
// In a game level it is the pause menu; in the "menu" level the same field holds the main menu. A field read
// off the cached gamemode, never a walk of the object array. Null while the gamemode is absent (boot,
// mid-travel), before the gamemode has made the widget, or when the widget is not live; a caller treats null
// as "not now" and asks again.
void* GamemodeMenu();

// Whether `menu`, a ui_menu_C handed to the caller (a tick's own self, never searched for), reads isPause, by
// the bool's byte offset and bit mask. False for null.
bool IsPauseInstance(void* menu);

// The in-game pause menu: GamemodeMenu() when that widget reads isPause, so null in the "menu" level, where
// the field holds the main menu. Same null cases otherwise.
void* PauseMenu();

// Whether the pause menu is up: the widget's own Visibility field is neither Collapsed (1) nor Hidden (2), which is what
// the game asks of it. A field read, for a caller on every tick; umg::WidgetVisibility is a call into the engine. False with
// no pause menu (the main menu, no world).
bool PauseMenuUp();

// Whether `menu`, the main menu, shows its bare first page: `switcher_widgets` on index 0, the page the game's own
// Escape and Back return to (every other index is one of its screens, or one of a mod's), with none of its dialogs over
// it (umg_mess, umg_exitConfirm, umg_resetSave, collapsed until raised). Null when bare, else what stands in the way, in
// words; a read that failed is said as such, never taken for bare.
const char* MainPageBlocker(void* menu);

}  // namespace ue_wrap::ui_menu
