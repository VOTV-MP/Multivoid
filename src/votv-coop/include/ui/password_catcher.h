// ui/password_catcher.h -- a join the Join by address window started and the host refused for its password brings the player
// back to that window, never to the end-reason dialog.
//
// The refusal listener (coop/session/join_progress) is told BEFORE a notice is stashed. It consumes a refusal only when the
// attempt in flight came from the direct window (session_manager::CurrentJoinAttempt) and the code is a missing, required
// or wrong password: it records the address, and no notice is stashed, so the dialog never shows. The next main-menu tick
// turns the record into an ask: the window opens with the address filled, the password box empty and focused, and the reason
// under the boxes. Any other refusal, and every other route, is the dialog's, as it was.

#pragma once

#include <string>

namespace ui::password_catcher {

// What the next showing of the direct window answers.
struct Ask {
    std::string address;
    std::string line;   // UTF-8, the reason under the boxes
};

// Registers the refusal listener, once, unless the drill's red arm leaves it off. Main-menu tick, game thread.
void Install();

// True once per consumed refusal, on the first main-menu tick after it: the ask is now pending and the direct window is to
// open. Game thread.
bool Tick();

// The ask the window's showing answers; true once, then it is gone. Game thread.
bool TakeAsk(Ask& out);

// The player chose a route to a screen, or the intent to open went unconsumed: an ask left over is not theirs. Game thread.
void ForgetAsk();

// The reason's text: "Wrong password." when `wrong`, else "This server needs a password.".
std::string Line(bool wrong);

}  // namespace ui::password_catcher
