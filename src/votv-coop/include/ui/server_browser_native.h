// ui/server_browser_native.h -- the multiplayer server browser as a native UMG screen: a user
// widget built by hand (reflection only, no blueprint, no pak), added as a child of the menu's
// widget switcher and shown by writing the switcher's active index, how the game shows its own
// sub-screens. The measured facts it rests on: a never-initialised user widget renders inside
// the live switcher; the subtree survives a forced garbage collection through the switcher's
// own properties, so rooting is not used; a tinted image with no resource draws a solid rect,
// the game's own dimming scrim; and the switcher fills the screen above the menu chrome, so we
// paint over it while the game's cursor still draws above us. The list (rows, id pairing,
// hover, selection) lives in ui/server_browser_rows.h; this file owns the window: the scrim,
// the frame, the title strip, the footer, the switcher lifecycle and the escape release. Every click and hover on the tabs, filters, rows, Back and the action bar
// arrives as an engine event (ue_wrap/widget_click). Game thread, from the menu's tick, except
// Open, an intent.

#pragma once

#include "ui/native_text_field.h"   // Field -- the search field the self-check types into

#include <cstdint>
#include <string>

namespace ui::server_browser_native {

// Ask for the browser. Safe from any thread and at any time, including from the harness
// mid-travel before a menu exists: it records a want-open intent that the menu tick consumes
// on a main-menu tick once the screen is built, and the intent expires if that never happens,
// so a join aborted into a world that never returns to the menu cannot leave a browser armed
// to pop up two sessions later.
void Open();

// Hide the screen (restoring the switcher's previous index if it is still ours) and drop any
// pending intent. Safe from any thread.
void Close();

// Close it right now, on the game thread, restoring the switcher index before returning. The
// deferred close is wrong for one caller, opening a sibling screen: both are children of one
// switcher, and the hosting window records the index it replaced so its back can restore it.
// If the browser is still the active child when the window opens, which a deferred close
// guarantees since the window's own tick runs later in the same menu tick, the window records
// the browser's index, the browser's later hide sees the index is no longer its own and skips
// the restore, and back lands the player on a browser whose shown flag is false: it paints,
// and every key and click it owns is dead, stranded until a level travel. The self-check could
// not see it, since it asserts the window up and the browser closed, both true while the
// chain was corrupt.
// Returns true when the hide is HELD (the switcher index could not be read, so the browser is still up and
// asks again next tick): a caller about to show a sibling keeps its open intent and waits, or the sibling
// would record the browser's page as the one to return to.
bool CloseNow();

// True while our screen is the switcher's active child. Reconciled against the live index
// every tick, so a sibling screen navigating away is observed rather than assumed.
bool IsOpen();

// Back, for the multiplayer-click drill to AIM at (coop/dev/multiplayer_click_drill); null before the screen is built.
void* BackButton();

// How many times the screen has been built: it grows by one each time a new menu instance gets one, so a caller that acts
// once per build (the dev autoopen) sees a rebuild. Game thread.
int BuildCount();

// The mod's language changed (coop/language): the built screen is let go, closed first if it is up, and built again at the
// next menu tick; the list's search text, tab, includes, sort and pick stay. Game thread.
void OnLanguageChanged();

// Which row the pointer is on, and which row is chosen; -1 or empty when none. Read-only, and
// it exists because those two facts had no observer outside the pixels: hover was silently
// dead for as long as the screen existed (the walk was gated on Slate's hover of the list,
// which reads false while the cursor is genuinely over it), and nothing could see it, because
// a highlight that never appears looks exactly like a cursor that was never there. The
// self-check asserts on these, and the Join button reads the selected id as its input.
int HoveredRow();

// The search field of the top strip, null before the screen is built. The self-check clicks and types into it like a player.
native_text_field::Field* SearchField();
const char* SelectedRowId();

// Why row `i` did not hover: dump its parts with their live visibility and rects. Diagnostic,
// dev path only.
void LogRowHitDiagnostics(int32_t i);

// Called from the multiplayer menu's tick post-observer, main menu only. `menu` is the live
// menu widget and `switcher` its widget switcher (null means no-op and retry next tick).
// Builds once per menu instance, fail-closed on donors.
void OnMenuTick(void* menu, void* switcher);


}  // namespace ui::server_browser_native
