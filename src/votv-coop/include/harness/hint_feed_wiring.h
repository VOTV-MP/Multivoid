// harness/hint_feed_wiring.h -- gives coop/notice/hint_feed the three things it needs from the rest of the mod, which it does not
// include: our chat feed (where a line goes when the player's popups are off), the hint's world context and its UTF-16 text, and
// the player's switches (held here, refreshed when the Settings row changes). The boot glue; nothing else of the mod is touched.

#pragma once

namespace harness::hint_feed_wiring {

// Once, at boot, as a game-thread task: the feed's wiring is game-thread state, and a line said on another thread is posted behind
// this task.
void Install();

}  // namespace harness::hint_feed_wiring
