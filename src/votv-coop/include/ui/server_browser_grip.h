// ui/server_browser_grip.h -- the server browser's window size and the corner grip that resizes it.
//
// The window is 980x662 Slate units at the least and grows from there; the player drags the grip in its bottom right corner
// and the size is remembered in the ini (browser.width, browser.height). The window stays centred, so its corner moves half as
// far as its size changes: the size changes by twice the cursor's travel. This file owns the size, the grip's widgets and the
// drag; the screen around it is ui/server_browser_native. Game thread only.

#pragma once

#include <cstdint>

namespace ui::native_screen {
class FitProbe;
}

namespace ui::server_browser_grip {

// The size the layout is measured at and the least the window is dragged to, in Slate units.
constexpr float kWindowW = 980.f;
constexpr float kWindowH = 662.f;

// Reads the size from the config once; kept across menu instances, so a rebuilt browser opens at the size it was left at.
void LoadSize();
// Reads it again from the rows: they were put back and the open window follows them on its next tick.
void Reload();
float Width();
float Height();

// Builds the grip into `shellOverlay` and applies the size to `frame` and `listBox`; `scrim` is the full-screen widget the
// screen's size is read from, and `fit` is told the window's height. The grip is cosmetic: the size holds without it.
void Build(void* shellOverlay, void* frame, void* listBox, void* scrim, ui::native_screen::FitProbe& fit);

// The menu instance died and took the widgets with it.
void Forget();

// The grip's button, the source of the drag's press and release events. Null before Build or when it could not be built.
void* Box();

// The largest the window may be: the screen it sits on, in Slate units, per axis. Unmeasured, only the config row's own ceiling
// holds. A screen smaller than the least size on an axis holds that axis to the screen.
void MaxSize(float& maxW, float& maxH);

// The screen was shown or came back: the size is held to the screen again (the saved one may be past it, as when the game moved
// to a smaller window), by Tick, once the screen has a laid-out rect to read. The rows keep the saved size until a drag.
void OnShown();
void Tick();

// A drag is under way, and how many times it has followed the pointer in this run.
bool Dragging();
uint32_t DragSteps();

// The drag ends where it is and the size is saved: the grip button's release, or the screen hidden with the button still
// down. A press on the grip starts a drag by the button's own event; no caller does.
void EndDrag();

// Every window message, from the window procedure: a window that loses the keyboard (WM_KILLFOCUS) or an app that loses
// activation (WM_ACTIVATEAPP with wParam 0) will not deliver the grip's release, so the drag under way ends at its next Follow,
// where it is, with the size saved. Any thread.
void OnWindowMessage(unsigned msg, uintptr_t wParam);

// One tick of a drag: the window follows the cursor. The pointer is read each tick between the press and the release,
// because the engine has no event for the pointer's travel; nothing else on this screen reads it.
void Follow();

}  // namespace ui::server_browser_grip
