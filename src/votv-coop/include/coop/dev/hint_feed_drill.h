// coop/dev/hint_feed_drill.h -- [dev] DOES OUR SYSTEM LINE REACH THE PLAYER THE WAY THE PLAYER ASKED, AND DOES THE FEED KEEP ITS PACE?
//
// One peer in a world with a local player (a solo world, a host, or a joined client), `hint_feed_drill` on. It says lines through
// coop/notice/hint_feed and reads what the hint feed raised and what the chat feed holds; only the rows of its own lines count.
// Six arms, each decided on an event, its red in brackets:
//   1  burst   three Join lines, an actor each, in one frame: ONE row names all three (`hint_feed_no_coalesce`: three rows).
//   2  switch  ui.messages.joins to chat: a join line is in the chat feed at once, no row (`hint_feed_ignore_choice`: a row).
//   3  popups  the game's own enablePopups off, which drops an addHint silently: in the chat (`hint_feed_ignore_popups`: a row).
//   4  kinds   a line of each Kind under each choice of its row (the answers have no `off`), judged by the feed's count of that Kind
//              and, for a popup, by the row raised (`hint_feed_ignore_choice`: the first chat or `off` leg).
//   5  cap     five lines of five kinds, once the feed is clear: three rows, two wait. Another row raised meanwhile: INVALID.
//   6  layout  the hint panel collapsed, so that no layout pass reaches its rows, one line raised: once the panel is shown
//              again the row's `pos` is the place its settled width gives (`hint_row_layout_off`: measured at width 0).
// The settings and the panel's visibility are put back whatever the verdict. Every wait ends INVALID, naming it, past a bound. The verdict is
// `rig: VERDICT hint_feed PASS|FAIL|INVALID`, said once.

#pragma once

namespace coop::dev::hint_feed_drill {

// Once per game-thread pump tick, after the hint feed's own Tick. A no-op unless the row is on, and once the verdict is said.
void Tick();

// `rig: READY <milestone>`: `solo-world`, `hosting` and `joined` say the world is up. Any thread (atomics only).
void OnMilestone(const char* milestone);

}  // namespace coop::dev::hint_feed_drill
