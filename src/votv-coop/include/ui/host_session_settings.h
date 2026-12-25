// ui/host_session_settings.h -- the "Host this game" window: what the host decides about the session before the game's own Play
// runs. The host bar (ui/host_bar) opens it over the game's Start game screen, as a modal in the dialogs' frame. It asks three
// things: the session's name, its password (an empty box asks none) and whether the server browser shows it. The line under them
// says who can join the game they make, and how, and follows every change; while Online services hold the server list back it
// says so, with a Turn on button (ui/services_turn_on) before Back and Host. How friends reach the game (Automatic or an open
// port) and the port are settings of the PC (Settings, Multiplayer: Connection and Hosting), which the window only reads.
// Escape or Enter in a text box leaves the box; with no box focused Escape is Back and Enter does nothing. Host checks what can
// be refused, arms the host intent (coop/session/host_intent), closes the window and runs the game's own Play on the selected
// save. Back keeps none of the answers. A level travel or the menu going releases the window.
// The answers are fixed for the session's life. Each is a Host-scope config row (net.lobby_*), written when Host is pressed.

#pragma once

#include <string>

namespace ui::host_session_settings {

// Registers the window's side of the host notices (coop/session/host_state): while the window is open an outcome of hosting
// reads on its status line. Once, at boot.
void Init();

// Opens the window: builds the tree and shows it. Game thread (the host bar's click). Does nothing while the window is up. A
// build or a show that fails is logged and told to the player as a notice.
void Open();

bool IsOpen();

// The Host and Turn on buttons, for a drill to aim at (each null while the window is not open).
void* HostButton();
void* TurnOnButton();

// The status line while Online services hold the server list back, in the mod's language.
std::string ServicesOffLine();

// For a drill, game thread: the session name's box (what a pointer aims at; null while the window is not open), whether it holds
// the keyboard, and its text.
void* NameBox();
bool NameFocused();
std::string NameText();

// The line under the answers for a game that is `listed`, has a `password`, is hosted with Online services on or off and with a
// server list that gives join `codes` or none (one not on a secure connection), without the line an Open port game adds about its
// port.
std::string WhoCanJoinText(bool listed, bool password, bool servicesOff, bool codes);

// For a drill, game thread: the password's box, whether it holds the keyboard and its text, and the Show in the server browser
// tick (null, false or empty while the window is not open).
void* PasswordBox();
bool PasswordFocused();
std::string PasswordText();
void* ListedButton();

// For a drill, game thread: whether the window's game is an Open port one, and the status line's text block (false or null while
// the window is not open).
bool OpenPortGame();
void* StatusText();
// The quiet line naming the save and the player limit: its text block, null while the window is not open.
void* SaveLineText();

}  // namespace ui::host_session_settings
