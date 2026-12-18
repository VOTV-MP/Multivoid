// coop/dev/text_field_drill.h -- [dev] DOES A PLAYER TYPE INTO THE DIRECT CONNECT BOX, AND DO ENTER AND ESCAPE ACT?
// Run solo at the main menu, native browser on, with the `drill_cursor` row on. The drill opens the browser and the
// Direct connect window the way a player does, walks the held pointer onto its address box (coop/dev/posted_click),
// clicks it, posts "127.0.0.1:1" as window character messages (FAIL once none is left in the queue and the box still
// differs) and, once the box reads that text back, posts one key or clicks OK:
//   enter    Enter. PASS the moment the screen's confirm reads the typed text (TakeConfirm takes it: no connection starts).
//   escape   Escape. PASS once a screen took its release edge (ui/native_keys): the box left the keyboard, kept its text,
//            nothing was confirmed and the window stays open.
//   ok       the pointer walked onto the OK button and clicked. PASS as for enter.
//   tab      Tab. PASS once the password box holds the keyboard and reads back "hunter2" typed into it, the first unchanged.
//            No red arm: it tests no code of ours, only that nothing of ours eats Tab or moves the focus, which the
//            engine's own Slate navigation does; a handler of ours that did either would make it FAIL.
// A FAIL is decided once the key-up (the click's button-up) has left the queue and a drain has begun since. Ends on
// `rig: VERDICT text-field PASS|FAIL|INVALID` (INVALID: a wait on the window past its bound, or the menu rebuilt).
// Red arms: `text_field_commit_off` leaves OnTextCommitted unbound (enter FAILs); `text_field_escape_take_off` leaves the
// Escape press unrecorded, so the screen closes on its release (escape FAILs); `input_screens_bind_off` leaves the Back
// and OK buttons' clicks unbound (ok FAILs).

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

// True when the red arm asks the input windows' Back and OK buttons to stay unbound. Latched on first call. Game thread.
bool InputScreensBindOff();

// True when the red arm asks a focused box that took an Escape press not to record it, so the screen reads the press's
// release as its own. Latched on first call. Game thread.
bool EscapeTakeOff();

}  // namespace coop::dev::text_field_drill
