// ui/window_filter.cpp -- see ui/window_filter.h.

#include "ui/window_filter.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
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

// Developer red arm: the filter lets the drill's posted event key go by.
bool EventKeysOff() {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::event_bind_window_off);
    return on;
}

// A press of a user-bound event key is taken when no overlay surface captures input and the game does not own text input;
// its auto-repeats are taken too and fire nothing. Only the press is recorded here; the event fires from a task posted to
// the game thread (ui/cheat_event_binds.h). It draws nothing, so whether the overlay came up is not asked. The cheap
// question first: with no bound key live, nothing after it is asked. The cheat drill's posted key is counted.
bool TakeEventKey(unsigned msg, uintptr_t wParam, intptr_t lParam) {
    namespace binds = ui::cheat_panes;
    namespace owner = coop::input::input_owner;
    if (msg != WM_KEYDOWN && msg != WM_SYSKEYDOWN) return false;
    const auto vk = static_cast<uint16_t>(wParam);
    const bool drill = vk != 0 && binds::DrillPost() == vk;
    const bool taken = !(drill && EventKeysOff()) && binds::EventBindsLive() && !ui::imgui_overlay::HoldsInput() &&
                       !ui::pause_menu_state::IsPauseMenuOpen() && (drill ? owner::KeyFreeOfTextOwner(vk) : owner::MayTakeKey(vk)) &&
                       binds::TryTriggerEventBind(vk, (lParam & (1 << 30)) != 0);
    if (drill) binds::CountDrillPost(taken);
    return taken;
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
