// ui/host_session_settings.h -- STEP 2 OF HOSTING: who is allowed to join this session.
//
// THE FLOW, and why it is a second window rather than more rows on the first. Browser ->
// "Host game" -> the hosting window (WHICH WORLD, HOW TO CONNECT) -> "Next" -> THIS (WHO MAY
// JOIN) -> "Host". The session's admission settings are therefore all chosen BEFORE the
// session exists.
//
// WHY THEY ARE FIXED FOR THE SESSION'S LIFE. An earlier plan made the lock EDITABLE
// MID-SESSION, which meant the master had to learn about a change after the announce --
// `/v1/heartbeat` carries `players_cur` and `listed` and has never carried `locked`, so it
// needed a new field, a new client setter, and a window where the browser shows a lock the host
// has already removed. Settling it before the announce means the value the master is told is
// the value the session has, for the session's whole life; re-hosting is how you change it, and
// the mid-session plumbing was reverted rather than left dark (RULE 2).

#pragma once

#include "coop/session/session_manager.h"

#include <string>

namespace ui::host_session_settings {

// Hand the hosting window's choices forward and show this screen. Safe from any thread:
// it records the intent and the next main-menu tick performs it (the switcher is driven
// through ProcessEvent).
//
// Everything needed to COMPLETE the host action travels in this call rather than being
// re-derived here -- there is one place that reads the save list and the connection rows,
// and it is the window the player just used.
void Open(const coop::session_manager::SaveChoice& choice, const std::string& serverName,
          int connMode);

bool IsOpen();

// An Open request is recorded and the screen is not up yet: the menu tick has not consumed it, or it was kept for want of a
// page to return to or a built screen. False once the screen shows or the request expired and was dropped.
bool OpenPending();

// ---- read-only seams, for the host-window drill to aim at and assert on ---------------
//
// `Back` is here because with no X on any of these screens, Back and ESC are the only ways out, so the one a pointer can
// reach owes a driven measurement rather than an assumption.
void* BackButton();

// The same for the host-window drill, which hosts through this window the way a player does: the Host button, the row
// that hides the session from the server browser (editable on DIRECT only), whether it is chosen, whether Host was
// pressed since the window opened, and the connection mode step one handed over (0 Automatic, 1 Direct).
void* HostButton();
void* HiddenRow();
bool  Hidden();
bool  HostAttempted();
int   ConnMode();

// Driven from the main-menu tick observer, beside the browser's and the hosting window's.
void OnMenuTick(void* menu, void* switcher);

}  // namespace ui::host_session_settings
