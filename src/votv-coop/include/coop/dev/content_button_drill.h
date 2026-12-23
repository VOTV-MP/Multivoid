// coop/dev/content_button_drill.h -- [dev] IS THE PLAYERS PAGE'S "CUSTOM CONTENT" BUTTON THERE FOR THE GUEST ONLY, AND DOES IT
// OPEN THE OFFER AGAIN?
//
// Both players of a two-player session, `content_button_drill` on, one launch. The host has a picture on offer: the picture drill's
// own fixture files in the rig's asset folder (rig_asset_folder) painted on a frame it spawns, so it starts its New Game with
// new_game_rules=customContent=1; the guest's content.custom is `ask`. The host opens the pause menu's Players page by posted
// clicks: the button is not there. The guest answers the offer window "Not now", opens its Players page: the button is there, a
// press opens the offer with "Back" at the left, a posted Escape closes it and the answer in force is still No.
// Not judged here: that Escape gives no answer of its own (native_dialog_drill, after a Yes), and the button following an offer
// that comes or ends while the page is open.
// Verdict `rig: VERDICT content-button PASS|FAIL|INVALID`: only the host says PASS, after the guest said it held.
// Red (the row's value red_always): the button shows whether or not there is a window to reopen: FAIL on the host's page.

#pragma once

namespace coop::dev::content_button_drill {

// Once per game-thread pump tick's tail. A no-op unless the row is on, and once done.
void OnFrameTail();

// `rig: READY <milestone>`: `hosting` drives the host, `joined` the client. Any thread (atomics only).
void OnMilestone(const char* milestone);

// True in the red arm: the button's visibility ignores whether there is a window to reopen (ui/pause_players). Latched.
bool IgnoresCanReopen();

}  // namespace coop::dev::content_button_drill
