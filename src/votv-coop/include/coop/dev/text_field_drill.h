// coop/dev/text_field_drill.h -- [dev] DOES A PLAYER TYPE INTO THE DIRECT CONNECT BOX, AND DO ENTER AND ESCAPE ACT?
//
// Run solo at the main menu, native browser on, with the `drill_cursor` row on. The drill opens the browser, opens the
// Direct connect window the way a player does, walks the held pointer onto its address box (coop/dev/posted_click),
// clicks it, posts "127.0.0.1:1" as window character messages and, once the box reads that text back, posts one key:
//   enter    Enter. PASS the moment the screen's confirm reads the typed text (ui/browser_input_screens hands it to
//            TakeConfirm, which takes it, so no connection is started). FAIL when the Enter's key-up has been read
//            from the window's queue, two ticks have passed and no confirm came, or the confirm read other text.
//   escape   Escape. PASS once the key was read and settled: the box no longer holds the keyboard, its text is what
//            was typed, nothing was confirmed and the Direct connect window is still open. FAIL at once on a confirm
//            or a closed window, after the settle when the box holds the keyboard or its text moved.
// It ends on `rig: VERDICT text-field PASS|FAIL|INVALID`; INVALID when a wait on the window procedure (the pointer
// reaching the box, the focus, the text) runs past its bound, or the menu is rebuilt under it. The red arm is the row
// `text_field_commit_off`, which leaves OnTextCommitted unbound, so the enter arm says FAIL. DEV-ONLY: it posts
// messages into the game window, behind its own config row.

#pragma once

#include <string>

namespace coop::dev::text_field_drill {

// Once per main-menu tick with the ui_menu_C. A no-op unless `text_field_drill` names an arm, and once the verdict
// is said. Game thread.
void Tick(void* menu);

// Direct connect's confirm, with the address it read. An armed drill takes it (true) and the screen starts no
// connection; false otherwise, and the screen goes on. Game thread.
bool TakeConfirm(const std::string& text);

// True when the red arm asks the text box's OnTextCommitted to stay unbound. Latched on first call. Game thread.
bool CommitOff();

}  // namespace coop::dev::text_field_drill
