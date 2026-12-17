// coop/input/game_window_proc.h -- the ONE subclass of the game window's procedure, and the
// fixed order its messages travel. Two modules used to subclass the same window on their own
// schedules: the shutdown handler from the boot pump, and the ImGui overlay from the first
// present. The overlay's hook therefore never existed under an RHI whose present the overlay does
// not wrap (the Vulkan one), so no hotkey or ImGui key arrived there, and a window recreated by the
// engine cut whichever subclass sat underneath out of the chain. Now one function owns the
// window, follows it when the engine recreates it, and calls, in this order:
//   1. the message filter (hotkeys, ImGui input, the pointer and Escape the native screens read), when one is set;
//   2. coop::shutdown::OnWindowMessage (the user-close signals), then the engine's procedure;
//   3. coop::shutdown::OnWindowMessageForwarded (the end-session veto, once the engine answered).
// The order is code here, not a registration. The one thing a layer above registers is the filter of
// stage 1: a single slot, not a list, because its answer ("consumed", with the procedure's return)
// decides whether stages 2 and 3 run, and its place is fixed. The overlay sets it as the first
// statement of ui::imgui_overlay::Init, before the subclass exists; a message that finds the slot
// empty goes straight on to stage 2.

#pragma once

#include <cstdint>

namespace coop::input::game_window_proc {

// The filter's signature is the window procedure's (HWND, UINT, WPARAM, LPARAM, LRESULT) in plain
// integer types, so this header stays free of the Windows headers. True means the message is
// consumed and `result` is the procedure's return; false means it goes on to the shutdown handling
// and the game. Called on every message, on the window procedure's thread.
using MessageFilter = bool (*)(void* hwnd, unsigned msg, uintptr_t wParam, intptr_t lParam, intptr_t& result);

// Set once, at boot, by the one layer that filters (the overlay), before Tick has subclassed any
// window. The slot is read with acquire on every message.
void SetMessageFilter(MessageFilter filter);

// Find the game window and subclass it; follow it when the engine destroys and recreates it.
// Called once from harness::Start so the menu is covered from the first frame, then from every frame
// tail of the pump (the play loop posts it at the main menu too). Game thread afterwards: one
// IsWindow call while a window is held, plus one enumeration a second to follow a larger visible
// window that appeared; an enumeration at most every 250 ms while none is.
void Tick();

// The subclassed window, or null before one was found (an HWND, as void* so the header stays
// free of the Windows headers).
void* Hwnd();

}  // namespace coop::input::game_window_proc
