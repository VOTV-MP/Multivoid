// ui/multiplayer_menu.h -- the entry points of Multivoid in VOTV's main menu.
//
// Injects one native UButton into ui_menu_C, positioned just ABOVE button_start (NEW GAME): "Join a game", which asks
// ui::server_browser_surface to open the server browser. Hosting is not a button of this menu: it is the host bar on the game's own
// Start game screen (ui/host_bar), which the menu tick installs. Gameplay layer
// (principle 7): it owns the FEATURE and reaches the engine only through ue_wrap (InjectCanvasButton, widget_click, and
// reflection for ui_menu_C's fields).
// A click is the button's own OnClicked: its entry names the button and a widget function the game never dispatches, and an
// interceptor on that function answers only for a bound button. The Tick POST observer on ui_menu_C injects the buttons.
#pragma once

#include "coop/subscription/subscriber_list.h"

#include <cstdint>
#include <optional>

namespace coop::multiplayer_menu {

// Resolve ui_menu_C + register the Tick observer. Called once, at boot: if the menu BP class is not loaded yet, class_ready
// installs when it is (under the menuline drill's red the call returns at once while the line is hidden). The row
// multiplayer_menu_off does not gate this: it hides the Join a game line alone, followed live, and the server browser, the
// host bar, the Players page and the menu's hide during a join run either way.
void Init();

// TEST hook: inject the button and the host bar onto the live ui_menu_C right now,
// deterministically (used by coop::dev::menu_proceed to avoid the observer-timing
// race in the brief screenshot window). Game thread only.
void ForceInjectNow();

// The mod's language changed (coop/language): the button's words are made anew. Game thread only.
void OnLanguageChanged();

// Whether our part of `menu`, the ui_menu_C instance (compared, never dereferenced), is in place: the Join a game button on
// it, or, while the line is hidden, the menu's pass having run on it. What a test waits on before it opens the browser.
// Game thread only.
bool IsInjectedInto(void* menu);

// Whether multiplayer_menu_off hides the Join a game line: there is then no button for a test to judge. Game thread only.
bool IsLineHidden();

// How many main-menu ticks have run the pass over the line and the host bar. What a test counts to say the menu has had its
// chance to follow a change. Game thread only.
uint32_t MenuPasses();

// Our version label's live ESlateVisibility; nullopt when none stands. What the menuline drill reads. Game thread only.
std::optional<uint8_t> VersionLabelVisibility();

// The Join a game button and our version label as they stand, null when absent. What the language drill reads. Game thread
// only.
void* JoinButton();
void* VersionLabel();

// Whether the Join a game button is now made hit-test-invisible because a browser is up (the edge the menu tick
// applies). What the browser-state drill reads. Game thread only.
bool IsButtonInputBlocked();

// The Join a game button's own live ESlateVisibility as the game reports it (0 Visible ... 3 HitTestInvisible), read
// through reflection; nullopt when the button is absent or the read failed. Game thread only.
std::optional<uint8_t> ButtonVisibility();

// The pause menu's own tick: each subscriber is called with the ui_menu_C instance (compared, never owned) on every tick of
// the pause menu, in the order added. Game thread. Add sites (harness boot, after Init): ui::pause_players::Install, which steps
// the Players page's picture bake, and ui::skins_screen::Install, which steps an open Skins screen; a tick before them is not
// replayed.
extern subscription::SubscriberList<void*> pauseFrame;

// The main menu's own tick, the same way: each subscriber is called with the ui_menu_C instance on every tick of the main
// menu (the announcement that the menu is up). Game thread. Add sites (harness boot): ui::settings_check_dialog::Init,
// ui::data_place_dialogs::Init, and ui::skins_screen::Install, which puts its menu line in and steps an open Skins screen.
extern subscription::SubscriberList<void*> mainFrame;

}  // namespace coop::multiplayer_menu
