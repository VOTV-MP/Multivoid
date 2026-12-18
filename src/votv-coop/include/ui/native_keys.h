// ui/native_keys.h -- the Escape and Tab keys of the game window, as the window's own messages say them.
//
// The native screens used to poll these keys (GetAsyncKeyState), which reads the OS and which a posted message never
// changes, so a drill that presses a key through the window's queue could not exercise what the screens do with it. Each
// is now what the window procedure records: each WM_KEYDOWN that begins a press is counted, and each WM_KEYUP is one
// release edge. A hand's keys and a drill's posted ones arrive alike.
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

// The number of Tab presses the window has seen, and the release edge of a Tab press (true once per release, with the
// press's id). Game thread (the screens' tick).
uint32_t TabPressCount();
bool TakeTabRelease(uint32_t& pressId);

// Every window message, from the window procedure: records Escape's and Tab's key-down (not its auto-repeats) and key-up,
// and drops a press in progress when the window loses the keyboard, whose release it will never see.
void OnWindowMessage(unsigned msg, uintptr_t wParam, intptr_t lParam);

// A screen's reading of a key: the release edge of a press that began while the screen was live. A press held as the
// screen opens (the one that opened it) is not the screen's, so its release does nothing; the first Take after Reset
// fixes the line, as the pointer's edge readers prime on their first tick. One per screen, game thread.
class PressEdge {
public:
    // The screen became live: presses that began earlier are not its.
    void Reset() { primed_ = false; }

protected:
    bool TakeFrom(bool edge, uint32_t pressId, uint32_t count);

private:
    bool     primed_ = false;
    uint32_t after_  = 0;
};

class EscapeEdge : public PressEdge {
public:
    // True once per release of an Escape press that began after the screen was primed; `pressId` is that press's.
    bool Take(uint32_t& pressId);
};

class TabEdge : public PressEdge {
public:
    // The same for Tab.
    bool Take(uint32_t& pressId);
};

}  // namespace ui::native_keys
