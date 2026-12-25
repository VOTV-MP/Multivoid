// coop/input/input_owner.h -- who owns the keyboard right now. The window-procedure detour
// swallows keys, so it must know whether the game is taking typed text: at the game's console
// the chat hotkey opened our chat instead of typing the letter (issue 5), and with dozens of
// game text surfaces an allowlist would be a site list; this is the invariant instead. Three
// independent terms, not one enum: which of our surfaces is up, whether the game owns typed
// text, and whether we are the foreground window vary independently, and each consumer reads
// the term it means. Staleness and the fail direction are per term: the surface and foreground
// terms are our own state, read synchronously, so a consumer may fail closed on them; the game
// term is republished by a game-thread tick and read as a relaxed atomic, so consumers fail
// open on it, a stale answer costing a hotkey rather than a character. The game term has two
// halves: the player's active interface is valid (the game's own guard: its key handler
// focuses that interface and presses the key through a virtual user, which is how the in-world
// screens receive text), evaluated at each hotkey edge; and a game widget holds user-zero
// focus, the 1 Hz backstop, which runs only while the game has put a UI input mode up and is
// blind to the virtual user, so it answers false at every in-world screen.

#pragma once

namespace coop::input::input_owner {

// Boot. Installs the seam on the game's three input-mode verbs, which is what tells this module
// whether a UI surface can hold focus at all; call it once from the mod's boot, before a world
// exists. Idempotent, and the tick retries until it takes.
void Init();

// Publishers.

// Game thread. `doFullScan` picks the cadence: false is the fast path only (a pointer read and
// one UFunction call, covering everything reachable through the active interface), true also
// asks every live game widget whether it has focus, the census outliers. The fast form at about
// 10 Hz, the full form at about 1 Hz, since it pays up to two dispatches a widget. Never from the
// window procedure or the render thread.
//
// The full scan runs only while a widget can hold focus at all -- a precondition, not a throttle:
// in game-only input the engine has focused the viewport and the scan has nothing to find.
// Unconditional, it cost up to 7,626 dispatches and 5.7 to 16.1 ms inside ONE frame, once a
// second, on a 8.4 to 9.1 ms frame.
//
// With a UI up it still costs one such pass of dispatches whenever focus is not on the remembered
// widget. The proper fix remains to answer at the hotkey edge rather than sweep for the answer;
// not done, since a naive move makes a press pay the sweep.
void TickGameThread(bool doFullScan);

// Game thread, from a native surface of ours with a text field, when it opens and when it goes: the term for a field of
// ours.
void PublishNativeOwnsText(bool owns);

// Game thread, from ui/native_surface: a join's cover is held, so every key is taken. While it is, both
// OverlayOwnsText and KeyFreeOfTextOwner say the keys are not free, function keys included.
void PublishCoverUp(bool up);

// A join's cover is held. Any thread.
bool CoverUp();

// Game thread. Whether a native text box of ours holds the keyboard now, asked of the engine where a key would be acted
// on; false until a box was built. The boxes' module is above this one, so it hands its question in with SetBoxProbe.
using BoxProbe = bool (*)();
void SetBoxProbe(BoxProbe probe);
bool BoxHoldsKeyboard();

// Readers, any thread, lock-free.

// A game UI holds keyboard focus: the console, the notebook, the laptop, the inventory search,
// the save-slot rename, the settings search. Up to one game-thread tick stale, so a caller
// treats it as do-not-take-the-key rather than as permission.
bool GameOwnsText();

// One of our text fields owns the keyboard (a native surface with one is up), or a join's cover is held. Our own state;
// exact.
bool OverlayOwnsText();

// The local player's active interface is valid (the in-game computer, the notebook, a console): the game has put its own
// input mode up. Game thread; memory reads of the published pawn, false until the first tick has seen it. Unlike
// GameOwnsText it leaves out the focus scan, which also sees the focus of our own native surfaces.
bool InterfaceOwnsInput();

// Whether the game is in game-only input, from the last input-mode or focus call heard (the game's own and ours):
// false when not every such call is being heard, so `gameOnly` says nothing. Any thread.
bool GameInputModeSeen(bool& gameOnly);

// What Windows names in front: a window of this process, another's, or none (a locked desktop, a switch in progress). Any
// thread.
enum class Front { Ours, Other, None };
Front ForegroundNow();

// The foreground window belongs to this process (true when it cannot be told, so a hotkey is not
// broken). The one answer every caller reads, the voice threads and the ui surfaces included: any thread.
bool IsForeground();

// Whether `vk` can type at all: false for the function keys and the modifiers, which the game turns into no text. Any thread.
bool CanType(unsigned vk);

// The composite every hotkey wants: may this key be taken away from the game? False whenever
// the game owns typed text, whenever we are not foreground, or whenever the answer is not yet
// known; fails open toward the game by construction. `vk` is required rather than a
// convenience: the game owning typed text is a property of the moment and the key, since with
// an interface open the game forwards every key into the focused widget, which does something
// with a letter and nothing with a function key. Per moment, every mod hotkey would die inside
// every game interface; per key, the function keys stay usable at the console while the chat,
// voice keys go to the game, and a player who rebinds chat to a function key
// can type at the console and chat.
bool MayTakeKey(unsigned vk);

// MayTakeKey without the foreground term: only whether the game, a menu text widget or a native field of ours owns `vk` right
// now. A dev drill running in a window nobody has focused asks this to learn every other gate holds.
bool KeyFreeOfTextOwner(unsigned vk);

// Whether a press of `vk` made now is typed into a text field (a join's cover counts as one: it takes every key): what a
// voice key asks at its press. Unlike KeyFreeOfTextOwner, an open screen with no focused field takes nothing, so a
// player talks at the signal desk. Game thread; it makes reflected calls.
bool TextFieldTakes(unsigned vk);

}  // namespace coop::input::input_owner
