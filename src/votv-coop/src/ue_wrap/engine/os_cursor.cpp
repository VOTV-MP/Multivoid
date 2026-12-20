// ue_wrap/engine/os_cursor.cpp -- see ue_wrap/engine/os_cursor.h.

#include "ue_wrap/engine/os_cursor.h"

#include <windows.h>

#include <cstdlib>

namespace ue_wrap::os_cursor {
namespace {

// How far the cursor read back may stand from the point set, per axis: desktop scaling rounds the point on the way in and out.
constexpr long kReadBackSlackPx = 2;

}  // namespace

bool Position(long& x, long& y) {
    CURSORINFO info{};
    info.cbSize = sizeof(info);
    if (!::GetCursorInfo(&info)) return false;
    x = info.ptScreenPos.x;
    y = info.ptScreenPos.y;
    return true;
}

Move MoveTo(void* gameWindow, long x, long y) {
    const HWND game = static_cast<HWND>(gameWindow);
    if (!game || ::GetForegroundWindow() != game) return Move::NotForeground;
    RECT client{};
    POINT origin{0, 0};
    if (!::GetClientRect(game, &client) || !::ClientToScreen(game, &origin)) return Move::Refused;
    if (x < origin.x + client.left || x >= origin.x + client.right || y < origin.y + client.top || y >= origin.y + client.bottom)
        return Move::OutsideWindow;
    if (!::SetCursorPos(static_cast<int>(x), static_cast<int>(y))) return Move::Refused;
    // SetCursorPos is silently clamped by a ClipCursor region and swallowed by the overlay's hook while one of its surfaces
    // captures the mouse, and still answers true: only the cursor itself says where it went.
    long gx = 0, gy = 0;
    return Position(gx, gy) && std::labs(gx - x) <= kReadBackSlackPx && std::labs(gy - y) <= kReadBackSlackPx ? Move::Moved
                                                                                                                : Move::Refused;
}

}  // namespace ue_wrap::os_cursor
