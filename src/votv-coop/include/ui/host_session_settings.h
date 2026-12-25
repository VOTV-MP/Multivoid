// ui/host_session_settings.h -- the "Host this game" window: what the host decides about the session before the game's own Play
// runs, asked on the game's Start game screen.
// THE FLOW. The player picks a save on the game's Start game screen and presses the host bar on it (ui/host_bar). This window
// stands over that screen, in the dialogs' frame (ui/native_window_frame) on the viewport through ui/native_surface, with the
// five answers: the session's name, who may join (anyone, or with a password), whether an Open port game shows in the server
// browser, and how it is hosted (Automatic, or an Open port). Under them it reads, and never writes, the port an Open port game
// will listen on (net.port). The menu's switcher is never written, so the Start game screen stays as it was under the window.
// While Online services hold the chosen server list back, the line says so and a Turn on button (ui/services_turn_on) stands
// between Back and Host. The window is modal: the scrim takes every click, and Escape and Enter reach the window first. Escape
// or Enter in a text box only leaves the box (its text stays); with no box focused Escape is Back and Enter does nothing, so the
// Host button is the only way to host. Host checks what can be refused, arms the host intent (coop/session/host_intent), closes
// the window and runs the game's own Play on the selected save; Back closes the window and leaves the Start game screen as it
// was. A level travel or the menu going releases the window; nothing opens it again.
// The answers are fixed for the session's life: the master is told what the session has, and re-hosting is how they change.
// Each is a Host-scope config row (net.lobby_*), written when Host is pressed and read back when the window opens.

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

// For a drill, game thread: the "Hosted with" button, whether it reads Open port, the port row's value and the status line's
// text block (each null or false while the window is not open).
void* HostingButton();
bool OpenPortChosen();
void* PortValue();
void* StatusText();

}  // namespace ui::host_session_settings
