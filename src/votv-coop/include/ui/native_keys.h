// ui/native_keys.h -- the Escape key of the game window, as the window's own messages say it.
//
// The native screens used to poll this key (GetAsyncKeyState), which reads the OS and which a posted message never
// changes, so a drill that presses a key through the window's queue could not exercise what the screens do with it. It
// is now what the window procedure records: each WM_KEYDOWN that begins a press is counted, and each WM_KEYUP is one
// release edge. A hand's key and a drill's posted one arrive alike. Tab is left to the engine's own Slate navigation.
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

// The two keys a modal native surface takes (ui/native_surface): Escape is Back, Enter is Confirm.
enum class ModalKey : uint8_t { Back, Confirm };
using ModalKeySink = void (*)(ModalKey key);

// Sets (or, with null, clears) the modal key sink: while one is set, a key-down of Escape or Enter is consumed by
// OnWindowMessage, the game and the screens beneath never see it, and the sink is called with it (once per press, never for an
// auto-repeat). The sink runs on the window procedure's thread and must only hand the key on (native_surface posts it to the
// game thread). With none set, nothing changes. Any thread.
void SetModalKeySink(ModalKeySink sink);

// How many Escape or Enter presses (not auto-repeats) the window procedure has seen, whether a sink took them or not: the
// event a drill waits on to know a posted key has been handled. Any thread.
uint32_t ModalKeysSeen();

// How many pointer moves (WM_MOUSEMOVE, WM_NCMOUSEMOVE) the window procedure has seen: a hand's and a drill's posted one alike.
// A screen that must not take a click made for what stood under a still pointer remembers it when it is built and answers
// only after it has advanced. Any thread.
uint32_t PointerMoves();

// Every window message, from the window procedure: records Escape's key-down (not its auto-repeats) and key-up, the list's navigation keys, counts the pointer's moves, and
// drops a press in progress when the window loses the keyboard, whose release it will never see. True when a modal key sink consumed the
// message (the caller drops it: the game must not see it).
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
