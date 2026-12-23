// harness/hint_feed_wiring.h -- gives coop/notice/hint_feed what it needs from the rest of the mod, which it does not include: our
// chat feed, the hint's world context and its UTF-16 text, the drill's reds, and the table of the rows that say where each Kind of
// line goes (held here, refreshed when a row changes). The boot glue; nothing else of the mod is touched.

#pragma once

namespace harness::hint_feed_wiring {

// Once, at boot, as a game-thread task: the feed's wiring is game-thread state, and a line said on another thread is posted behind
// this task.
void Install();

// The table's own checks, once per process: every Kind has a player's row, the answers are never hidden or silenced whatever the
// rows say, and the host's rule wins. Logs one line.
bool RunSelftest();

}  // namespace harness::hint_feed_wiring
