// ui/browser_input_screens.h -- the address, the game code and the lobby password are typed in their OWN small native windows,
// never in the browser's layout.
//
// THE SHAPE IS THE GAME'S OWN SUB-WINDOW, not an overlay. VOTV's Language window is a SIBLING
// SWITCHER SCREEN -- the settings screen is not behind it, it has been replaced -- and that
// measurement is what ruled out an overlay dialog. So each of these is a real child
// of `ui_menu_C::switcher_widgets`, built once per menu instance, exactly like the browser.
// A window that stands on the viewport (the dialogs, the Host this game window) is a native surface instead: ui/native_surface.

#pragma once

#include <string>

namespace ui::browser_input_screens {

// WHICH of the screens. They share every line of their construction and differ only in their title, their label, the
// row they read and write, and what their confirm button does -- so they are one screen with a `Kind`, not three modules.
// DirectConnect is the Join by IP window (address and password), JoinCode the Join by code window (a masked code box and the
// password box the host's ask uses), LobbyPassword the prompt for a locked row.
enum class Kind { DirectConnect, LobbyPassword, JoinCode };

// THE PASSWORD PROMPT IS OPENED WITH THE ROW IT IS FOR, because by the time the player finishes typing, the browser's
// selection may have moved. The prompt appears when Join is pressed on a locked row whose version matches, and it carries
// that row with it.
void OpenPasswordPrompt(const std::string& masterUrl, const std::string& lobbyId,
                        const std::string& displayName, int hostProto,
                        const std::string& hostGame, const std::string& hostGameBuild);

// Ask for a screen. Safe from any thread: it records the intent and the next main-menu
// tick performs it, the same deferral the browser uses (the switcher
// is driven through ProcessEvent, which is game-thread only).
void Open(Kind kind);

// The status line `kind`'s screen shows under its boxes right now, empty before it is built. Game thread.
std::string StatusText(Kind kind);

// The mod's language changed (coop/language): an open window closes, and the built windows are let go and built again at
// the next menu tick. Game thread.
void OnLanguageChanged();

// Close whichever is open, deferred the same way. `IsOpen` answers for either.
void Close();
bool IsOpen();

// The text in the first box of `kind`'s screen right now, empty before the screen is built.
// What the selftest reads back after typing into the window. Game thread.
std::string FieldText(Kind kind);

// The first box of `kind`'s screen as a widget and whether it holds the keyboard focus, and its confirm button, for a
// drill that clicks them as a player does. Null / false before the screen is built. Game thread.
void* FieldBox(Kind kind);
bool FieldFocused(Kind kind);
void* ConfirmButton(Kind kind);
// The Join by code window's Open Settings button, for the same; null before the screen is built. Game thread.
void* SettingsButton();

// The second box of `kind`'s screen (Join by IP's password), for the drill that Tabs into it: its text, and whether
// it holds the keyboard focus. Empty / false when the screen has no second box or is not built. Game thread.
std::string SecondFieldText(Kind kind);
bool SecondFieldFocused(Kind kind);

// Driven from the main-menu tick observer, beside the browser's own.
void OnMenuTick(void* menu, void* switcher);

// The windows' own table check, at boot: every kind has its row and its index, each confirm reaches the door its window is for
// (the code window the code door, the IP window the address door), only the IP window prefills from the ini, the code
// window's label names the selected list, and a refused code join replaces the boxes with its text. Logs; true when every check
// passed.
bool RunSelftest();

}  // namespace ui::browser_input_screens
