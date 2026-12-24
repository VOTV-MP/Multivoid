// coop/dev/menu_proceed.h -- TEST-ONLY auto-advance past VOTV's begin/OMEGA
// content-warning screen, so autonomous screenshot runs can reach the MAIN MENU
// (where the injected Join a game button lives).
//
// VOTV's menu cursor is raw-input driven (the engine recenters the OS cursor every
// frame at the menu), so
// synthetic OS clicks (mouse_event / SetCursorPos / PostMessage) do NOT activate a
// menu button. Instead this fires the begin-screen "Proceed" button's OnClicked
// handler directly via reflection.
//
// STRICTLY a dev/test tool (RULE 3): gated by env VOTVCOOP_MENU_PROCEED=1, NEVER on
// by default -- the content warning is a real legal/content gate the shipping mod
// must never auto-skip.

#pragma once

namespace coop::dev::menu_proceed {

// If VOTVCOOP_MENU_PROCEED=1, arm a bounded retry that fires the begin-screen
// Proceed handler once ui_menu_C is live. No-op otherwise.
void Init();

// True when Init found the helper armed (VOTVCOOP_MENU_PROCEED=1); false on a run that never arms it.
bool Armed();

// True once an armed helper has brought the main menu up and injected the Join a game button, its last staging step (the point
// where it logs MENU-SHOT READY). Any thread.
bool Ready();

// True once an armed helper has given up: the main menu will not come up staged. Any thread.
bool Failed();

}  // namespace coop::dev::menu_proceed
