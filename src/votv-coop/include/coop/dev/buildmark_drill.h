// coop/dev/buildmark_drill.h -- [dev] the proof of the build mark: that the players of a session and the rows of the
// server browser read the mark the host and the list give them, and that what is drawn says it. The arms are the
// buildmark_drill row's: list, send, page and browser.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::buildmark_drill {

// Once per frame tail, for list, send and page; a single enum read when off. Game thread. It prints, on a change:
//   buildmark: list <playerNo>=<signed|unsigned|unknown> ...       each player of the roster snapshot
//   buildmark: page <playerNo> mark=<mark> row="<text>" help=<0|1>  the picked player, while the Players page is open
// `row` is the details column's "Multivoid" value read off the widget, empty while the row is collapsed; `help` is
// whether the column's text holds the paragraph that says what "unsigned build" means.
// send (the host) also sends one BuildSignature to the first client whose world is ready, which a client refuses by
// its role. page (a client) waits for its join, opens the pause menu, presses Players and picks the host's card and
// its own with posted mouse messages (drill_cursor=1), takes a picture of each (coop-screenshots/) and says
// `buildmark: page done`. It says no PASS: the rig judges the lines. It says `rig: VERDICT buildmark INVALID` when it
// could not do its part, FAIL when a press it made was handled with no effect.
void OnFrameTail(coop::net::Session* session);

// Once per native-browser menu tick, for browser: solo at the main menu, drill_cursor and build_trust_test_key on,
// net.master_custom at the rig's fake master with --build-marks. It opens the browser and More info, picks each of the
// five fixture rows, reads the drawn "Multivoid" value and the line under it, and says
// `rig: VERDICT buildmark-browser PASS|FAIL|INVALID`. The text is judged in full in English; in another language by
// the number and by whether the line stands. `menu` is the ui_menu_C, `shown` whether the browser says it is open.
// A no-op in every other arm and once the verdict is said. Game thread.
void TickBrowser(void* menu, bool shown);

// The menu instance the run was on is gone: a run holding the pointer says INVALID and gives it back. Game thread.
void OnBrowserGone();

}  // namespace coop::dev::buildmark_drill
