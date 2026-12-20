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

// Resolve ui_menu_C + register the Tick observer (idempotent). Safe to call at
// boot: if the menu BP class is not loaded yet, a bounded retry re-attempts until
// it resolves. Gated off by [coop] multiplayer_menu=0 in multivoid.ini.
void Init();

// TEST hook: inject the button and the host bar onto the live ui_menu_C right now,
// deterministically (used by coop::dev::menu_proceed to avoid the observer-timing
// race in the brief screenshot window). Game thread only.
void ForceInjectNow();

// Whether the Join a game button is present on `menu`, the ui_menu_C instance (compared, never
// dereferenced). What a test waits on after ForceInjectNow. Game thread only.
bool IsInjectedInto(void* menu);

// Whether the Join a game button is now made hit-test-invisible because a browser is up (the edge the menu tick
// applies). What the browser-state drill reads. Game thread only.
bool IsButtonInputBlocked();

// The Join a game button's own live ESlateVisibility as the game reports it (0 Visible ... 3 HitTestInvisible), read
// through reflection; nullopt when the button is absent or the read failed. Game thread only.
std::optional<uint8_t> ButtonVisibility();

// The pause menu's own tick: each subscriber is called with the ui_menu_C instance (compared, never owned) on every tick of
// the pause menu, in the order added. Game thread. Add site: ui::pause_players::Install (harness boot, after Init), which steps
// the Players page's picture bake; a tick before it is not replayed.
extern subscription::SubscriberList<void*> pauseFrame;

// True while VOTV's native pause/ESC menu (ui_menu_C with isPause) is currently up.
// Backed by a freshness-stamped atomic the game-thread Tick observer updates, so this
// is RENDER-THREAD / WndProc safe. The ImGui overlay reads it to NOT draw the passive
// coop HUD (chat feed / nameplates) or open the chat input over the modal pause menu.
// Auto-clears ~250 ms after the pause menu stops ticking (closed or back in gameplay).
bool IsPauseMenuOpen();

}  // namespace coop::multiplayer_menu
