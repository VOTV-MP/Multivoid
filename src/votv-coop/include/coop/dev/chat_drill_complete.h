// coop/dev/chat_drill_complete.h -- the chat drill's complete arm (ini chat_drill=complete / env
// VOTVCOOP_CHAT_DRILL; every peer): the chat bar's command completion, driven by the keys a player
// presses and judged by what the field and the command's reply then show.
//
// A host starts once its world has settled and its first client is world-ready, so no window launches
// and takes the foreground while the bar is open. The bar is opened through the function the T hotkey
// calls once only the foreground gate blocks it (a rig's windows stay in the background; the log says
// so). Stage one posts a prefix giving THIS peer two or more candidates as WM_CHAR and Tab as WM_KEYDOWN:
// Tab twice must leave the first, then the second, in place; a pick then replaces the second. Stage two
// clears the field with Backspace and types the shortest prefix of `help` that is one match: Tab must
// leave `/help `. Expected text is what CompleteCommandLine returns, and each verdict waits for the bar's
// own count of Tabs or inserts handled. Enter submits; the first reply must be help's header.
// [CHAT-DRILL]: "<role> PASS", "FAIL: <why>", "ABORT: INVALID, <what it waited for>" or no prefix fits.
// Red: chat_complete_break fails at the first Tab.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::chat_drill_complete {

// Advance this peer's phases; called by chat_drill while its arm is `complete`. Game thread.
void Tick(coop::net::Session* session);

// The session ended: the phases start over, the reply observer is cleared and a bar the drill
// opened is closed.
void OnDisconnect();

}  // namespace coop::dev::chat_drill_complete
