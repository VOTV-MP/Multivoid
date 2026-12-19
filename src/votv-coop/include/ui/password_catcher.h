// ui/password_catcher.h -- a join the Join by IP window or the Join by code window started and the host refused for its
// password brings the player back to that window, never to the end-reason dialog.
//
// The refusal listener (coop/session/join_progress) is told BEFORE a notice is stashed. It consumes a refusal only when the
// attempt in flight came from one of the two windows (session_manager::CurrentJoinAttempt) and the code is a missing, required
// or wrong password: it records the address (a code join has none, and the code is never held here), and no notice is stashed,
// so the dialog never shows. The next main-menu tick turns the record into an ask: the window opens with the address filled,
// the password box empty and focused, and the reason under the boxes. Any other refusal, and every other route, is the
// dialog's, as it was.
//
// A join by code has a second listener here, session_manager's observer of its end, told once for every way the join ends. A
// password refusal keeps the code the window holds (decided from the ending, never from what the menu tick took). The player's own game's code reopens the window with its
// boxes empty and a line saying so. Every other ending says so once (TakeCodeSpent), and the window lets the code go.

#pragma once

#include <string>

namespace ui::password_catcher {

// What the next showing of a window answers, and which window it is.
struct Ask {
    std::string address;
    std::string line;   // UTF-8, the reason under the boxes
    bool        code = false;       // the Join by code window answers it, not the Join by IP window
    bool        password = true;    // a password was asked (its box is cleared and focused), not an own-game line
};

// Registers the refusal listener, once, unless the drill's red arm leaves it off, and the code join's end observer. Main-menu
// tick, game thread.
void Install();

// True once per consumed refusal, on the first main-menu tick after it: the ask is now pending and the direct window is to
// open. Game thread.
bool Tick();

// The ask the window's showing answers; true once, then it is gone. Game thread.
bool TakeAsk(Ask& out);

// Whether the pending ask is the Join by code window's. Game thread.
bool AskIsForCode();

// Whether a join by code's password ask is recorded or pending: the window will come back for the code it holds. Any thread.
bool CodeAskStands();

// True once after a code join ended in a way that wants the code gone: every ending but a password ask the catcher answered.
// Game thread.
bool TakeCodeSpent();
// The player chose a route to a screen, or the intent to open went unconsumed: an ask left over is not theirs. Game thread.
void ForgetAsk();

// The reason's text: "Wrong password." when `wrong`, else "This server needs a password.".
std::string Line(bool wrong);

// The decision to keep or let go of a code at each way a join by code ends, from stated endings. Once-guarded; true when every arm
// passed.
bool RunSelftest();

}  // namespace ui::password_catcher
