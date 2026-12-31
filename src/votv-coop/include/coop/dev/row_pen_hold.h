// coop/dev/row_pen_hold.h -- [dev] a drill's hold on the incoming rows of the saved-signal and mail lanes: a held lane
// treats a row that arrives as if it had not settled yet. Its shadow, polls, outgoing rows and deletes go on. Only a
// drill sets it. Beside it, the reds of the drills that judge the signal lane's pen, default off. Game thread.

#pragma once

namespace coop::dev::row_pen_hold {

enum class Lane { Signals, Mails };

// Logs a line at each change.
void Set(Lane lane, bool held);
bool Holds(Lane lane);

// The reds, each a config row read once: whether the signal lane clears its pen when a host's last guest leaves too
// (`row_pen_edge_off`), whether it forwards none of the pen's lines to a joiner (`row_pen_forward_off`), and whether it
// answers "not now" where the game refused a row (`row_pen_not_now`).
bool EdgeOffRed();
bool ForwardOffRed();
bool NotNowRed();

}  // namespace coop::dev::row_pen_hold
