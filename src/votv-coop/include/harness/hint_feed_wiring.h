// harness/hint_feed_wiring.h -- gives coop/notice/hint_feed the three things it needs from the rest of the mod, which it does not
// include: our chat feed (where a line goes when the player's popups are off), the hint's world context and its UTF-16 text, and
// the player's switches. The boot glue; nothing else of the mod is touched.

#pragma once

namespace harness::hint_feed_wiring {

// Once, at boot, before the first Say.
void Install();

}  // namespace harness::hint_feed_wiring
