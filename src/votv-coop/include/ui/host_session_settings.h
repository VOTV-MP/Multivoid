// ui/host_session_settings.h -- the "Host this game" window: what the host decides about the session before the game's own Play
// runs, asked on the game's Start game screen.
//
// THE FLOW. The player picks a save on the game's Start game screen and presses the host bar on it (ui/host_bar). This window
// stands over that screen, on the viewport, with the five answers: the session's name, who may join (anyone, or with a password),
// whether an Open port game shows in the server browser, and how it is hosted (Automatic, or an Open port). The menu's switcher
// is never written, so the Start game screen stays as it was under the window. Host checks what can be refused, arms the host
// intent (coop/session/host_intent), closes the window and runs the game's own Play on the selected save; Back closes the
// window and leaves the Start game screen as it was. The answers are fixed for the session's life: the master is told what
// the session has, and re-hosting is how they change. Each is a Host-scope config row (net.lobby_*), written when Host is
// pressed and read back when the window opens.

#pragma once

namespace ui::host_session_settings {

// Ask for the window. The next main-menu tick shows it (the switcher is driven through ProcessEvent, which is game-thread only,
// and needs the menu), so the call only records the request. Game thread.
void Open();

bool IsOpen();

// The Host button, for a drill to aim at.
void* HostButton();

// Driven from the main-menu tick observer, beside the browser's.
void OnMenuTick(void* menu, void* switcher);

// The menu's class left: the window is released at once (it is pinned, and a pin must not outlive the menu it was built on). The
// window also goes at the host press and at every level travel.
void OnMenuGone();

}  // namespace ui::host_session_settings
