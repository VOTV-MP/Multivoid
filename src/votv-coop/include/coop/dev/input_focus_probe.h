// coop/dev/input_focus_probe.h -- see the .cpp for what each sample measures.
//
// DIAGNOSTIC ONLY, armed by VOTVCOOP_INPUT_PROBE=1 (NoteWndProcThread alone is always on). Decides whether a reflected
// UWidget::HasKeyboardFocus() over the three engine editable-widget classes is a
// usable "the game owns typed text" predicate (the input-ownership arc).

#pragma once

#include <cstdint>

namespace coop::dev::input_focus_probe {

// True when VOTVCOOP_INPUT_PROBE=1. Cheap after the first call.
bool IsArmed();

// From the harness's boot: when armed, asks for presented frames (coop/dev/presented_frame).
void OnBoot();

// Call once per presented frame. No-ops unless armed; at most one game-thread
// sample per second (the scan walks GUObjectArray, so it is never a hot path).
void NoteFrame();

// ---- the window's messages, called by ui/window_filter ------------------------

// Which thread the window procedure runs on, logged once per process; every message asks. A hotkey can
// ask "does the game own typed text" synchronously at the keydown only if that is the game thread.
// Always on: one relaxed load per message once logged.
void NoteWndProcThread();

// The gate state at the moment of the decision. Passed rather than read: a key message is decided by
// the values that were true when it arrived.
struct KeyGates {
    bool chat;     // our chat input is open
    bool pause;    // VOTV's own pause menu is up
};

// One line for one key message, naming what arrived and what the window filter decided to do with it,
// while armed. Messages that are no key are dropped here, so a call site passes every message. A keypress
// is a sequence: the WM_CHAR is queued by the message pump before the window procedure sees the KEYDOWN,
// so swallowing the keydown does not stop the char.
void NoteKeyMsg(unsigned msg, uintptr_t wParam, const char* verdict, KeyGates gates);

}  // namespace coop::dev::input_focus_probe
