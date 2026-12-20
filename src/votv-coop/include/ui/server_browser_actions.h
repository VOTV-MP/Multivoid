// ui/server_browser_actions.h -- the native server browser's buttons: Refresh in the top strip, and the footer's Join by IP,
// Join by code, Open Settings and Join. Before it, the native screen could show servers and select one and then do nothing
// with either.
//
// PRINCIPLE 7: this is presentation. It authors no joining of its own -- it calls the `coop::session_manager` entry points.
// Game thread only, like every other native-screen TU.

#pragma once

namespace ui::server_browser_actions {

// Builds Refresh into `strip`, the top strip (a HorizontalBox), styled from `donorBtn` (the game's own
// `ui_saveSlots_C.button_back`, so the buttons carry its press and hover sounds). False if the button could not be built.
bool BuildRefresh(void* strip, void* donorBtn);

// Builds the footer's buttons into `footer`, a HorizontalBox, after Back: Join by IP, Join by code and Open Settings on the left
// (the last only while the list says Online services are off, SyncEnabled), then Join at the right edge. Returns false if any
// button could not be built; the caller treats that as a build failure rather than shipping a footer with a hole in it.
bool BuildFooter(void* footer, void* donorBtn);

// Binds the buttons' OnClicked (ue_wrap/widget_click), called by the screen's build once every button exists. A click then
// reaches the handler as Slate completes it, on the button's own release, in the window it happened in: no poll of the mouse, no
// foreground test, and a button the chosen slot disables raises none. False when a button is missing or a bind was refused; the
// caller releases the screen. The red arm of the multiplayer-click drill leaves them unbound.
bool BindEvents();

// Enable Join while the chosen master slot has an address and a row is picked (the game's Play waits for a picked slot the same
// way); it is disabled while the slot has none (the Custom tab before an address is set). Written only on a change; call it after
// the slot, the list or the pick changed.
void SyncEnabled();

// Open Settings is shown while the list shows the Online-services-off notice (panels::ServicesOffNoticeShown) and hidden
// otherwise. SyncEnabled does it too; the menu tick calls it after the list's own repaint, which can raise or clear the notice.
// Cheap per call: it asks the engine on a change only.
void SyncSettings();

// Join the picked server, as the button does: a double click and Enter call it too. Every way it can decline is a sentence in
// the status cell and a token in LastOutcome.
void Join();

// Drop every widget pointer and the buttons' click rows. Called when the menu instance dies, and when a build is abandoned
// after its buttons were bound -- the widgets died with it and holding them across instances is how a stale pointer becomes a
// fault.
void Forget();

// The buttons, for the self-check to AIM at. Null before they are built.
//
// Pointers rather than "click it for me" helpers on purpose: a test that calls Join() directly proves the function runs and
// nothing else, while the defect this screen has actually suffered is a control that draws and cannot be reached. The
// self-check reads each widget's screen rect, puts the real cursor on it and delivers a real press-release, so what passes is
// the whole path -- layout, hit test, Slate's click, our bound handler -- and not just the tail.
void* JoinButton();
void* RefreshButton();
void* SettingsButton();

// WHAT THE LAST CLICK DECIDED, as a short stable token. Empty until one is handled.
//
// It exists because every one of Join's outcomes is a SENTENCE in the status cell, and a sentence is not observable to anything
// but a human reading the screen -- so "the button is wired" and "the button did nothing" produce identical evidence.
//
// Tokens: "connect:none" (nothing selected) / "connect:self" (your own server) / "connect:full" / "connect:password" /
// "connect:started" / "connect:refused" (refused before it started; the connect-failed notice is up) / "connect:busy" /
// "connect:nomaster" / "refresh" / "direct" / "code" / "settings". They are
// TOKENS, not the player-facing text: the sentences are free to be reworded and translated, and an assertion must not break when
// they are.
const char* LastOutcome();

}  // namespace ui::server_browser_actions
