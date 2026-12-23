// ui/overlay_diag.h -- the diagnostic instruments of the window's messages, off the window filter: the window
// procedure's thread, logged once, and the key-message trace (VOTVCOOP_INPUT_PROBE=1, sharing its arming with
// coop/dev/input_focus_probe).
//
// NO STATE REGISTRATION. Every gate a line reports (chat, pause) is passed in per call: a context struct handed over
// at init would be a second copy of the state with its own lifetime, and an instrument whose inputs can go stale
// reports a state nobody was in.

#pragma once

#include <windows.h>

namespace ui::overlay_diag {

// ---- GATE 3: which thread is the WndProc? -------------------------------------
//
// Called from `ui/window_filter` on every message; logs ONCE. The answer decides an architecture, not
// a detail: if the WndProc runs on the GAME thread, a hotkey can ask "does the game own typed text"
// SYNCHRONOUSLY at the keydown, exactly and with no staleness, instead of reading a value
// republished by a polled tick. Windows delivers messages to the thread that CREATED the window and
// UE4 creates its window on the game thread, so it probably does -- but that is an inference, and
// the whole input-binding design turns on it.
//
// Always on (one atomic exchange per message, one log line per process), because the answer is
// worth more than the byte it costs and a probe you have to remember to arm is a probe that is off
// when the question comes up.
void NoteWndProcThread();

// ---- the key trace -----------------------------------------------------------

// The gate state at the moment of the decision. Passed rather than read: a key message is
// decided by the values that were true WHEN it arrived.
struct KeyGates {
    bool chat;     // our chat input is open
    bool pause;    // VOTV's own pause menu is up
};

// One line for one key message, naming what arrived and what the window filter decided to do with it.
// Non-key messages are dropped HERE, so a call site passes every message.
//
// The trace exists because a keypress is a SEQUENCE -- a KEYDOWN, then a WM_CHAR that
// `TranslateMessage` had already queued in the PUMP before `DispatchMessage` ever reached our
// detour -- whose later members can be decided by state an earlier member changed. Reasoning about
// one message at a time hid that for months.
void NoteKeyMsg(UINT msg, WPARAM wParam, const char* verdict, KeyGates gates);

}  // namespace ui::overlay_diag
