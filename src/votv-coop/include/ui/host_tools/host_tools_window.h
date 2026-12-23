// ui/host_tools/host_tools_window.h -- the window of the player tools ("Tools"): the kit's two-pane frame with a tab strip,
// a status line and Close, a modal that gives way to a waiting dialog. It shows the tabs this player has by the rights as
// they are, follows a change of right while it is up (the open tab kept, else Myself), and closes on Escape, on Close, at a
// session's end, when net.cheats goes off, when a change of right leaves this player nothing in it and when its surface is
// released. A tab is a ui/host_tools/host_tools_tab. Game thread only.

#pragma once

#include <string>

namespace ui::native_tabs { class Tabs; }

namespace ui::host_tools::window {

// Once, in the harness boot before any session: the watches of the rights, of the last request's status and of a session's end.
void Install();

// Opens the window over the world in play; does nothing when it is up, and logs why when it cannot be built (the game's
// menu widget, which donates the looks, is not there).
void Open();
void Close(const char* why);
bool IsOpen();

// Whether this player has anything in the window: the host or a solo player, a guest who holds the cheats right or the free
// camera's, or one the Developer tab is offered to. Myself stands in the strip either way, with no row for anybody else.
bool HasContent();

// Every frame: the open tab's timed reads; returns at once while the window is closed.
void Tick();

// [dev] For the drill: the strip, the msgid of the tab at a place in it (null past its end), the msgid of the open tab (null
// while closed), the Close button and the status line's text.
const ui::native_tabs::Tabs& DevStrip();
const char* DevStripName(int place);
const char* DevCurrent();
void* DevCloseButton();
std::string DevStatus();
// [dev] The drill's red: the window stops following a change of right.
void DevNoFollow(bool on);

}  // namespace ui::host_tools::window
