// ui/window_filter.cpp -- see ui/window_filter.h.

#include "ui/window_filter.h"

#include "coop/dev/solo_tilde_drill.h"
#include "coop/input/game_window_proc.h"
#include "coop/input/input_owner.h"
#include "ui/cheat_event_binds.h"
#include "ui/imgui_overlay.h"
#include "ui/native_keys.h"
#include "ui/native_pointer.h"
#include "ui/overlay_diag.h"
#include "ui/pause_menu_state.h"

#include <windows.h>

#include <cstdint>

namespace ui::window_filter {
namespace {

// A press of a user-bound event key is taken when no overlay surface captures input and the game does not own text input;
// its auto-repeats are taken too and fire nothing. Only the press is recorded here; the event fires from a task posted to
// the game thread (ui/cheat_event_binds.h). The cheap question first: with no bound key live, nothing after it is asked.
bool TakeEventKey(unsigned msg, uintptr_t wParam, intptr_t lParam) {
    return (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) && ui::imgui_overlay::ImguiReady() && ui::cheat_panes::EventBindsLive() &&
           !ui::imgui_overlay::HoldsInput() && !ui::pause_menu_state::IsPauseMenuOpen() &&
           coop::input::input_owner::MayTakeKey(static_cast<unsigned>(wParam)) &&
           ui::cheat_panes::TryTriggerEventBind(static_cast<uint16_t>(wParam), (lParam & (1 << 30)) != 0);
}

bool Body(void* hwnd, unsigned msg, uintptr_t wParam, intptr_t lParam, intptr_t& result) {
    ui::overlay_diag::NoteWndProcMsg(msg);
    ui::overlay_diag::NoteWndProcThread();
    ui::native_pointer::OnWindowMessage(msg, wParam, lParam);
    if (ui::native_keys::OnWindowMessage(msg, wParam, lParam) || TakeEventKey(msg, wParam, lParam)) {
        result = 0;
        return true;
    }
    return ui::imgui_overlay::HandleWindowMessage(hwnd, msg, wParam, lParam, result);
}

// The drill that asks what is done with the tilde key (coop/dev/solo_tilde_drill.h) is the one reader of the watched key: one
// relaxed load per message, zero while the drill is off. A probe, not a feature.
bool OnMessage(void* hwnd, unsigned msg, uintptr_t wParam, intptr_t lParam, intptr_t& result) {
    namespace drill = coop::dev::solo_tilde_drill;
    const unsigned watched = drill::WatchedVk();
    const bool probe = watched != 0 && msg == WM_KEYDOWN && wParam == watched;
    if (probe) drill::CountMet();
    const bool kept = (probe && drill::RedKeep()) || Body(hwnd, msg, wParam, lParam, result);
    if (probe && kept) drill::CountKept();
    return kept;
}

}  // namespace

void Init() { coop::input::game_window_proc::SetMessageFilter(&OnMessage); }

}  // namespace ui::window_filter
