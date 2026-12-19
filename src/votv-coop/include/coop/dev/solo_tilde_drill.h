// coop/dev/solo_tilde_drill.h -- [dev] DOES THE OVERLAY PASS THE TILDE KEY TO THE GAME IN A SOLO WORLD?
// The key is the overlay's player list in a coop session and the game's outside one (a console-enabling mod binds it).
// Run on one peer that loaded a world with no session (menu_autoload, `rig: READY solo-world`), `solo_tilde_drill` on. Once the
// overlay is up, the drill posts one tilde press to the game window and reads the window procedure's own count of it:
// met, and kept from the game or not. That is the whole measurement: whether the game acts on a key posted into a window
// nobody has focused is the rig's limit, so what the game does with the key (the console opening) is proven by hands-on.
// PASS: met and passed on. FAIL: met and kept (red: `solo_tilde_red`). INVALID: no overlay, or the message never arrived.
// Says `rig: VERDICT solo-tilde PASS|FAIL|INVALID`, then releases the key. The overlay's foreground test is waived while
// armed (the rig window is nobody's focus).

#pragma once

namespace coop::dev::solo_tilde_drill {

// The row `solo_tilde_drill` is on. Latched on first call. Any thread.
bool Armed();

// The red arm `solo_tilde_red`: the overlay takes the key with no session test, as it did before. Latched on first call.
bool RedSwallow();

// A rig milestone (rig_ready.h): `solo-world` starts the drill. Atomics only, so any thread.
void OnMilestone(const char* milestone);

// The world tick (harness/session_runtime.cpp), `sessionRunning` false in a world with no session and true while one runs.
// A no-op unarmed or after the verdict; a session running before the verdict ends the drill INVALID, since the key is the
// player list there and nothing is measured. Game thread.
void Tick(bool sessionRunning);

}  // namespace coop::dev::solo_tilde_drill
