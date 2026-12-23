// coop/dev/vidcam_hint_drill.h -- drill: a recording's start says how it stops (config row vidcam_hint_drill =
// off|host|client, env VOTVCOOP_VIDCAM_HINT_DRILL; the named role only; drill_cursor=1 with it).
//
// Once per process, when the peer is in a gameplay world with its player, it puts a video camera into the local hand
// through the game's own hold step (coop/dev/drill_hand) and left-clicks in the world, which starts a recording; exactly
// one hint row must then name the key of the player's "rotate" action. It stops the take as the row says: it opens the
// camera's screen with that action and clicks the record button on it (the controls tab first when another page stands).
// After the take's export a second click starts another recording, and still one row may stand. It closes the screen with
// Escape, saves coop-screenshots/vidcam-hint.png and says `rig: VERDICT vidcam-hint PASS`; FAIL is a wrong row count; INVALID names the step the game did not do.
// The red (vidcam_hint_red) leaves the watch unregistered, so the first count is zero: FAIL. Lines tagged
// [VIDCAM-HINT-DRILL].

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::vidcam_hint_drill {

// Advance this peer's phases. Every pump tick in a world; a latched read when off. Game thread.
void Tick(coop::net::Session* session);

// The session ended: a wait in progress is dropped. The once-per-process latch is not cleared.
void OnDisconnect();

}  // namespace coop::dev::vidcam_hint_drill
