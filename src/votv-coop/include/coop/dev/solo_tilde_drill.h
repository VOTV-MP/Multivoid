// coop/dev/solo_tilde_drill.h -- [dev] DOES THE OVERLAY PASS THE TILDE KEY TO THE GAME?
// The key is the game's: the overlay keeps no surface on it, so a console-enabling mod that binds it sees every press.
// Run on one peer in a world (`rig: READY solo-world`, or `world-ready` on a session host), `solo_tilde_drill` on. Once the
// overlay is up, the drill posts one tilde press to the game window and reads the window filter's own count of it: met,
// and kept from the game or not. That is the whole measurement: whether the game acts on a key posted into a window
// nobody has focused is the rig's limit, so what the game does with the key (the console opening) is proven by hands-on.
// PASS: met and passed on. FAIL: met and kept (red: `solo_tilde_red`, which keeps the posted key before the filter's body
// runs, so the green is shown able to fail). INVALID: no overlay, or the message never arrived.
// Says `rig: VERDICT solo-tilde PASS|FAIL|INVALID`, then releases the key.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::solo_tilde_drill {

// The row `solo_tilde_drill` is on. Latched on first call. Any thread.
bool Armed();

// A rig milestone (rig_ready.h): `solo-world` or `world-ready` starts the drill. Atomics only, so any thread.
void OnMilestone(const char* milestone);

// The world tick (harness/session_runtime.cpp); `session` is the running session, null with none. A no-op unarmed or after
// the verdict. A client waits for its join to be over, and every peer for no surface of ours to own input, before the press.
// Game thread.
void Tick(coop::net::Session* session);

// The window filter's probe (ui/imgui_overlay.cpp), one call per message. The virtual key the drill has posted, 0 until
// then and whenever the drill is off. Any thread (a relaxed load).
unsigned WatchedVk();

// The filter met the watched key's press / kept it from the game. Any thread (atomics).
void CountMet();
void CountKept();

// The red arm `solo_tilde_red` is on (latched on first call). The filter returns it for the watched key before its body runs.
bool RedKeep();

}  // namespace coop::dev::solo_tilde_drill
