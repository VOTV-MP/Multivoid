// coop/dev/row_pen_hold.h -- [dev] a drill's hold on the incoming rows of the saved-signal and mail lanes: a held lane
// treats a row that arrives as if it had not settled yet. Its shadow, polls, outgoing rows and deletes go on. Only a
// drill sets it. Game thread.

#pragma once

namespace coop::dev::row_pen_hold {

enum class Lane { Signals, Mails };

// Logs a line at each change.
void Set(Lane lane, bool held);
bool Holds(Lane lane);

}  // namespace coop::dev::row_pen_hold
