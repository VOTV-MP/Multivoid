// coop/dev/hint_feed_drill.h -- [dev] DOES OUR SYSTEM LINE REACH THE PLAYER THE WAY THE PLAYER ASKED, AND DOES THE FEED KEEP ITS PACE?
//
// One peer in a world with a local player (a solo world, a host, or a joined client), `hint_feed_drill` on. It says lines through
// coop/notice/hint_feed and reads what the hint feed raised and what the chat feed holds; only the rows of its own lines count.
// Five arms, each decided on an event:
//   1  burst    three Join lines with an actor each (Hfa, Hfb, Hfc), said in one frame: ONE row names all three. Decided when
//               the first row naming one of them is raised. Red `hint_feed_no_coalesce`: three rows, FAIL.
//   2  switch   ui.messages.joins to chat (waited for on the place the wiring holds): a join line is in the chat feed at once, the
//               hint feed was given nothing. Red `hint_feed_ignore_choice`: the line was queued as a row, FAIL.
//   3  popups   the game's own enablePopups off (which makes lib_C::addHint drop a row silently): the line is in the chat feed at
//               once, the hint feed was given nothing. Red `hint_feed_ignore_popups`: the line was queued, FAIL.
//   4  kinds    a line of each Kind under each choice of its row (the answers have no `off`), judged by the feed's count of that
//               Kind and, for a popup, by the row raised. Red `hint_feed_ignore_choice`: FAIL at the first chat or `off` leg.
//   5  cap      five lines of five kinds in one frame, once the feed is clear: three are raised and two wait. A row of another
//               line raised meanwhile makes the arm INVALID, never a FAIL.
// The settings are put back whatever the verdict. Every wait ends INVALID, naming it, past a bound. The verdict is
// `rig: VERDICT hint_feed PASS|FAIL|INVALID`, said once.

#pragma once

namespace coop::dev::hint_feed_drill {

// Once per game-thread pump tick, after the hint feed's own Tick. A no-op unless the row is on, and once the verdict is said.
void Tick();

// `rig: READY <milestone>`: `solo-world`, `hosting` and `joined` say the world is up. Any thread (atomics only).
void OnMilestone(const char* milestone);

}  // namespace coop::dev::hint_feed_drill
