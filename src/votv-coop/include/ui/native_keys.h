// ui/native_keys.h -- the Escape key of the game window, as the window's own messages say it.
//
// The native screens used to poll this key (GetAsyncKeyState), which reads the OS and which a posted message never
// changes, so a drill that presses a key through the window's queue could not exercise what the screens do with it. It
// is now what the window procedure records: each WM_KEYDOWN that begins a press is counted, and each WM_KEYUP is one
// release edge. A hand's key and a drill's posted one arrive alike. Tab is left to the engine's own Slate navigation, except
// while a modal sink set with the list's keys takes it.
//
// A press has an id, so a screen and a text box can agree on which Escape they mean: the box that takes a press (it
// leaves the box and keeps the screen open) records the id, and the screen skips the release of that same id.

#pragma once

#include <cstdint>

namespace ui::native_keys {

// The number of Escape presses the window has seen (the first press is 1). A screen that opens remembers it, so a press
// that began before the screen did, whose release comes later, is not the screen's. Any thread.
uint32_t PressCount();

// True from an Escape key-down until its release edge has been taken: the press in progress, whose id is written to
// `pressId`. Any thread.
bool EscapeDown(uint32_t& pressId);

// The release edge of an Escape press: true once per release, with the press's id. Game thread (the screens' tick).
bool TakeEscapeRelease(uint32_t& pressId);

// The list's navigation keys: Up, Down and Enter, counted as the window procedure sees them (a held Up or Down repeats, and
// each repeat counts, so a held key walks the list).
enum class Nav { Up, Down, Enter };

// The presses of `key` since the last take, then zero. One reader per key (the browser's tick). Game thread.
int TakeNav(Nav key);

// The screen became live: presses before it are not its.
void ResetNav();

// The keys a modal native surface takes (ui/native_surface). Escape is Back and Enter is Confirm, for every sink. The rest
// reach only a sink set with the list's keys: Tab, Up, Down, PageUp and PageDown, and CaretMoved, which says that a press
// of the left button or of Left, Right, Home or End may have moved a text field's caret.
enum class ModalKey : uint8_t { Back, Confirm, Tab, Up, Down, PageUp, PageDown, CaretMoved };
using ModalKeySink = void (*)(ModalKey key);
using EnterPasses = bool (*)();

// Sets (or, with null, clears) the modal key sink: while one is set, a key-down of Escape or Enter is consumed by
// OnWindowMessage, the game and the screens beneath never see it, and the sink is called with it (once per press, never for an
// auto-repeat). With `navKeys`, a key-down of Tab, Up, Down, PageUp or PageDown is consumed and handed over too, each
// auto-repeat as well, so a held key walks a list; the character message of a consumed Tab, Enter or Escape is consumed;
// and the sink is told CaretMoved for the left button and Left, Right, Home and End, whose messages are NOT consumed. With
// `enterPasses`, each key-down of Enter asks it first: on true, Enter is neither consumed nor handed to the sink, so a box of
// several lines writes a new line with it, and the screens beneath still do not record it. The sink runs on the window
// procedure's thread and must only hand the key on (native_surface posts it to the game thread). With none set, nothing
// changes. Any thread.
void SetModalKeySink(ModalKeySink sink, bool navKeys, EnterPasses enterPasses);

// How many Escape or Enter presses (not auto-repeats) the window procedure has seen, whether a sink took them or not: the
// event a drill waits on to know a posted key has been handled. Any thread.
uint32_t ModalKeysSeen();

// How many Enter key-downs a modal surface has let through to the engine (its `enterPasses` said yes), auto-repeats
// among them: what a drill reads to know where an Enter went. Any thread.
uint32_t EntersPassed();

// The left-button presses the window procedure has seen (WM_LBUTTONDOWN and WM_LBUTTONDBLCLK: a window class with CS_DBLCLKS
// delivers the second press of a double click as the latter): a hand's and a drill's posted one alike, each with the time
// the message carries (GetMessageTime, the clock of GetTickCount), which is the time of the press and not of its handling. A
// press is in a BURST with the one before it when it came less than the system's double-click time after it.
// LeftPressSeen says whether any press was seen; LeftBurstStartMs is the message time of the press that began the current
// burst, so a screen shown at a tick knows that a click whose burst began before that tick, or within a window of it, is the tail
// of a click aimed at what stood there before. MsSinceLeftPress is the age of the last press, the largest value before any.
// The window procedure writes these on the game thread, where the screens' click handlers read them. Any thread.
bool LeftPressSeen();
uint32_t LeftBurstStartMs();
uint32_t MsSinceLeftPress();

// Whether a press comes too soon after a screen appeared: it began less than `windowMs` after `appearedMs`. Both times are
// in the clock of GetTickCount, and the difference is signed, so a press made before the screen and handled after it is too
// soon, and so is one the hook never saw (an older burst start).
constexpr bool ComesTooSoon(uint32_t burstStartMs, uint32_t appearedMs, int32_t windowMs) {
    return static_cast<int32_t>(burstStartMs - appearedMs) < windowMs;
}
static_assert(ComesTooSoon(900, 1000, 500), "a press made before the screen answers nothing, whenever it is handled");
static_assert(ComesTooSoon(1499, 1000, 500), "a press within the window answers nothing");
static_assert(!ComesTooSoon(1500, 1000, 500), "a press after the window answers");
static_assert(ComesTooSoon(0xFFFFFF00u, 0x10u, 500), "a press made before the screen, the clock wrapped between them");
static_assert(!ComesTooSoon(0x200u, 0xFFFFFFF0u, 500), "a press after the window, the clock wrapped between them");

// What a screen asks in its click handler: true when no left press was seen, or the current burst's first press comes too
// soon (ComesTooSoon), so a double click on what opened the screen answers nothing on it. Any thread.
bool LeftClickTooSoon(uint32_t appearedMs, int32_t windowMs);

// How many left presses the window procedure has seen, so that a sink told CaretMoved tells a press from a caret key: a
// press moved the count. Any thread.
uint32_t LeftPresses();

// Every window message, from the window procedure: records Escape's key-down (not its auto-repeats) and key-up, the list's
// navigation keys and the left button's presses, and drops a press in progress when the window loses the keyboard, whose release
// it will never see. True when a modal key sink consumed the message (the caller drops it: the game must not see it); a key
// the sink consumed is not recorded in the list's navigation counts.
bool OnWindowMessage(unsigned msg, uintptr_t wParam, intptr_t lParam);

// A screen's reading of Escape: the release edge of a press that began while the screen was live. A press held as the
// screen opens (the one that opened it) is not the screen's, so its release does nothing; the first Take after Reset
// fixes the line, as the pointer's edge readers prime on their first tick. One per screen, game thread.
class EscapeEdge {
public:
    // The screen became live: presses that began earlier are not its.
    void Reset() { primed_ = false; }

    // True once per release of an Escape press that began after the screen was primed; `pressId` is that press's.
    bool Take(uint32_t& pressId);

private:
    bool     primed_ = false;
    uint32_t after_  = 0;
};

}  // namespace ui::native_keys
