// coop/interactables/sat_console_screen.h -- the SAT console this machine's terminal shows, on every peer.
//
// The host tells each console's printed lines and busy flag (sat_console_sync). This machine keeps them by console
// and shows those of the console its player last walked up to or used: the shown console's lines go onto the
// terminal as they come, after whatever the terminal printed itself. A console left keeps what the terminal showed at
// it, its later lines added behind, and coming back shows that again. Game thread.

#pragma once

#include <string>

namespace coop::sat_console_screen {

// Whether the shown console is busy, by the level the host last told.
bool ShownBusy();

// The terminal's console moved: show the console its player last walked up to or used. One pointer read in the
// steady state.
void FollowShown();

// A console's lines, or its busy level, as the host told them.
void ApplyShow(const std::wstring& panel, const std::wstring& log);
void ApplyBusy(const std::wstring& panel, bool busy);

// This machine's terminal ran a body of its own: while the shown console is busy, that flag is the console's.
void AfterLocalBody(void* term);

// The session's end: the busy flag held only as the shown console's is let go, then (after the lane has discarded its
// terminals, whose end still paints) the kept screens and the console shown are forgotten.
void ReleaseLocal();
void Clear();

}  // namespace coop::sat_console_screen
