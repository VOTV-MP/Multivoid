// ui/host_session_settings.h -- the "Host this game" window: what the host decides about the session before the game's own Play
// runs. The host bar (ui/host_bar) opens it over the game's Start game screen, as a modal in the dialogs' frame. It asks the
// session's name, its password (an empty box asks none), whether the server browser shows it, the player limit and the
// connection type. Under them a box says who can join the game they make and how, how the connection is set up, and in amber
// whether cheats are on and which Co-op rules the host changed; it follows every change, and while Master server and relay hold the
// server list back it says so, with a Turn on button (ui/services_turn_on) before Back and Host.
// Escape or Enter in a text box leaves the box; with no box focused Escape is Back and Enter does nothing; with a drop-down's
// list down they are the list's. Host checks what can be refused, arms the host intent (coop/session/host_intent), closes the
// window and runs the game's own Play on the selected save. Back keeps none of the answers. A level travel or the menu going
// releases the window.
// The answers are fixed for the session's life and written when Host is pressed: the name, password and listing are Host-scope
// rows (net.lobby_*), as is the connection type; the player limit is the row the Settings screen writes (net.max_players).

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

// The status line while Master server and relay hold the server list back, in the mod's language.
std::string ServicesOffLine();

// The line saying how a connection is set up, in the mod's language: NAT traversal / relay (`direct` false) by net.ice as read
// at the opening, port forwarding (`direct` true) naming the port the host will listen on.
std::string ConnectionHint(bool direct);

// For a drill, game thread: the amber lines at their longest (every rule changed, each in its longest word), and a call that
// shows `text` as the amber lines of the open window.
std::string LongestRules();
void ShowRulesText(const std::string& text);

// For a drill, game thread: the session name's box (what a pointer aims at; null while the window is not open), whether it holds
// the keyboard, and its text.
void* NameBox();
bool NameFocused();
std::string NameText();

// The first lines under the answers for a game that is `listed`, has a `password`, hosted with Master server and relay on or off
// and with a server list that gives join `codes` or none (one not on a secure connection), without the connection line under
// them.
std::string WhoCanJoinText(bool listed, bool password, bool servicesOff, bool codes);

// For a drill, game thread: the password's box, whether it holds the keyboard and its text, and the Show in the server browser
// tick (null, false or empty while the window is not open).
void* PasswordBox();
bool PasswordFocused();
std::string PasswordText();
void* ListedButton();

// For a drill, game thread: the Player limit and Connection type drop-downs and the Back button (null while the window is not
// open), and the player limit picked, as its token.
void* LimitCombo();
void* TypeCombo();
void* BackButton();
std::string PickedLimit();

// For a drill, game thread: whether the connection picked is port forwarding, and the text blocks under the answers: the status
// one and the amber one under it (false or null while the window is not open).
bool OpenPortGame();
void* StatusText();
void* RulesText();
// The quiet line naming the save and the one under the box about the profile: their text blocks, each null while the window is
// not open, the second also while it is not due.
void* SaveLineText();
void* ProfileLineText();

}  // namespace ui::host_session_settings
