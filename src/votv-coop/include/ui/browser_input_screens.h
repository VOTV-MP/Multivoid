// ui/browser_input_screens.h -- the address and the nickname are typed in their OWN small native windows, never in the
// browser's layout.
//
// THE SHAPE IS THE GAME'S OWN SUB-WINDOW, not an overlay. VOTV's Language window is a SIBLING
// SWITCHER SCREEN -- the settings screen is not behind it, it has been replaced -- and that
// measurement is what ruled out an overlay dialog. So each of these is a real child
// of `ui_menu_C::switcher_widgets`, built once per menu instance, exactly like the browser and
// the hosting window.

#pragma once

#include <string>

namespace ui::browser_input_screens {

// WHICH of the two screens. They share every line of their construction and differ only in
// their title, their label, the row they read and write, and what their confirm button
// does -- so they are one screen with a `Kind`, not two modules.
enum class Kind { DirectConnect, LobbyPassword };

// THE PASSWORD PROMPT IS OPENED WITH THE ROW IT IS FOR, because by the time the player finishes
// typing, the browser's selection may have moved. The prompt appears when Connect is pressed on
// a locked row whose version matches, and it carries that row with it.
//
// It also closes parity divergences the browser declares against the ImGui
// fallback: direct-IP connect and the address being remembered.
// `session_manager::ConnectDirect` has worked the whole time -- it was homeless, not missing --
// and a LAN-only host is reachable by no other route, so this is a functional hole rather than
// a convenience.
void OpenPasswordPrompt(const std::string& masterUrl, const std::string& lobbyId,
                        const std::string& displayName, int hostProto,
                        const std::string& hostGame, const std::string& hostGameBuild);

// Ask for a screen. Safe from any thread: it records the intent and the next main-menu
// tick performs it, the same deferral the browser and the hosting window use (the switcher
// is driven through ProcessEvent, which is game-thread only).
void Open(Kind kind);

// Opens the direct window for a join the host refused for its password: `address` filled, the password box cleared and focused,
// `line` (UTF-8) under the boxes as the reason. Safe from any thread, deferred as Open is. The refusal catcher calls it on the
// main-menu tick after a password refusal, having acknowledged the notice and closed the join's origin.
void OpenDirectForPassword(const std::string& address, const std::string& line);

// The line the catcher puts under the boxes: "Wrong password." when `wrong`, else "This server needs a password.".
std::string PasswordLine(bool wrong);

// The status line `kind`'s screen shows under its boxes right now, empty before it is built. Game thread.
std::string StatusText(Kind kind);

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

// The second box of `kind`'s screen (Join by address's password), for the drill that Tabs into it: its text, and whether
// it holds the keyboard focus. Empty / false when the screen has no second box or is not built. Game thread.
std::string SecondFieldText(Kind kind);
bool SecondFieldFocused(Kind kind);

// Whether a direct join the window confirmed still waits on its refusal: set at the confirm, cleared when the player leaves the
// screen or chooses another route. The password drill reads it as the refusal arrives. Safe from any thread.
bool OriginArmed();

// Driven from the main-menu tick observer, beside the browser's own.
void OnMenuTick(void* menu, void* switcher);

}  // namespace ui::browser_input_screens
