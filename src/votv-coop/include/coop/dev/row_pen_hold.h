// coop/dev/row_pen_hold.h -- [dev] a drill's two holds on the lanes that keep a list on the host. A held lane (the
// saved signals, the mails) treats a row that arrives as if it had not settled yet; its shadow, polls, outgoing
// rows and deletes go on. A lane that is away (those two and the meadow database) reads as if its list were gone,
// as between two worlds. Only a drill sets them. Beside them, the reds of the drills that judge the signal lane's
// pen and the joiner's seed, default off. Game thread.

#pragma once

namespace coop::dev::row_pen_hold {

enum class Lane { Signals, Mails, Meadow };

// The hold on incoming rows, of Signals and Mails. Logs a line at each change.
void Set(Lane lane, bool held);
bool Holds(Lane lane);

// The list reads as away, of all three; Meadow's is that lane's own DebugAway, which its teardown also clears, so a
// drill that keeps it over a session's last guest sets it again. Logs a line at each change.
void SetAway(Lane lane, bool away);
bool Away(Lane lane);

// The reds, each a config row read once: whether the signal lane clears its pen when a host's last guest leaves too
// (`row_pen_edge_off`), whether it forwards none of the pen's lines to a joiner (`row_pen_forward_off`), whether it
// answers "not now" where the game refused a row (`row_pen_not_now`), whether the lanes tell the ready peers nothing
// before a slot is ready (`join_seed_flush_off`), and whether a list that is away drops the joiner's snapshot
// (`join_seed_owed_off`).
bool EdgeOffRed();
bool ForwardOffRed();
bool NotNowRed();
bool FlushOffRed();
bool OwedOffRed();

}  // namespace coop::dev::row_pen_hold
