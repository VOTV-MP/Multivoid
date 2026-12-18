// ui/server_browser_actions.h -- the native server browser's action bar: CONNECT, HOST and
// REFRESH. Before it, the native screen could show servers and select one and then do nothing with
// either, and `ui/host_window_native` had no way in but a dev flag.
//
// WHY A SEPARATE TU. `server_browser_native.cpp` is past the 800-LOC soft cap, and the modular
// rule's extraction trigger says new code that is conceptually its own subsystem goes in its own
// file rather than growing that one further. An action bar qualifies: it owns three buttons, their
// placement, their click routing and the sentences they produce, and holds no row state and no
// screen state. (The row model is a second, larger extraction still owed.)
//
// PRINCIPLE 7: this is presentation. It authors no hosting and no joining of its own -- it calls
// the same `coop::session_manager` entry points the ImGui browser calls, so the two surfaces
// cannot drift into two different meanings of "Connect". Game thread only, like every other
// native-screen TU.

#pragma once

namespace ui::server_browser_actions {

// Build the BUTTON BAND into its two columns (UVerticalBoxes), styled from `donorBtn` (the game's own
// `ui_saveSlots_C.button_back`, so the buttons carry its press and hover sounds): the game's save-slot
// band: buttons that fill their column, in two equal columns under the list. The left column takes Connect, Join by IP
// and Host game; the right Update list and Change name. The caller adds Back under the left one.
//
// Returns false if any button could not be built; the caller treats that as a build failure rather
// than shipping a band with a hole in it.
bool Build(void* leftCol, void* rightCol, void* donorBtn);

// Binds the five buttons' OnClicked (ue_wrap/widget_click), called by the screen's build once every button exists. A click
// then reaches the handler as Slate completes it, on the button's own release, in the window it happened in: no poll of the
// mouse, no foreground test, and a button the chosen slot disables raises none. False when a button is missing or a bind
// was refused; the caller releases the screen. The red arm of the multiplayer-click drill leaves them unbound.
bool BindEvents();

// Enable HOST while the chosen master slot has an address, and CONNECT while it has one and a row is
// picked (the game's Play waits for a picked slot the same way); both are disabled while the slot has
// none (the Custom tab before an address is set). Written only on a change; call it after the slot,
// the list or the picked row changed.
void SyncEnabled();

// Drop every widget pointer and the buttons' click rows. Called when the menu instance dies, and when a build is abandoned
// after its buttons were bound -- the widgets died with it and holding them across instances is how a stale pointer
// becomes a fault.
void Forget();

// The three buttons, for the self-check to AIM at. Null before Build.
//
// Pointers rather than "click it for me" helpers on purpose: a test that calls DoConnect()
// directly proves the function runs and nothing else, while the defect this screen has
// actually suffered is a control that draws and cannot be reached. The self-check reads
// each widget's screen rect, puts the real cursor on it and delivers a real press-release,
// so what passes is the whole path -- layout, hit test, Slate's click, our bound handler -- and not just the tail.
void* HostButton();
void* ConnectButton();
void* RefreshButton();

// WHAT THE LAST CLICK DECIDED, as a short stable token. Empty until one is handled.
//
// It exists because every one of CONNECT's outcomes is a SENTENCE IN THE FOOTER, and a sentence is
// not observable to anything but a human reading the screen -- so "the button is wired" and "the
// button did nothing" produce identical evidence.
//
// Tokens: "connect:none" (nothing selected) / "connect:self" (your own server) /
// "connect:started" / "connect:refused" (refused before it started; the connect-failed notice is up)
// / "connect:busy" / "connect:nomaster" / "host" / "host:nomaster" (the chosen slot has no master) /
// "refresh". They are TOKENS, not the player-facing
// text: the sentences are free to be reworded and translated, and an assertion must not break when
// they are.
const char* LastOutcome();

}  // namespace ui::server_browser_actions
