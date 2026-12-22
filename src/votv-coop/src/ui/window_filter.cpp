// ui/window_filter.cpp -- see ui/window_filter.h.

#include "ui/window_filter.h"

#include "coop/comms/chat_sync.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/input_focus_probe.h"
#include "coop/dev/solo_tilde_drill.h"
#include "coop/input/game_window_proc.h"
#include "coop/input/input_owner.h"
#include "ui/chat/chat_bar.h"
#include "ui/chat/chat_lines.h"
#include "ui/cheat_event_binds.h"
#include "ui/imgui_overlay.h"
#include "ui/native_keys.h"
#include "ui/native_pointer.h"
#include "ui/native_surface.h"
#include "ui/overlay_diag.h"
#include "ui/overlay_hotkeys.h"
#include "ui/pause_menu_state.h"
#include "ue_wrap/core/game_thread.h"

#include <windows.h>

#include <atomic>

#include <cstdint>

namespace ui::window_filter {
namespace {

// lParam of a key and character message: bit 30 says the key was already down (an auto-repeat), bits 16-23 are the key's
// scan code.
constexpr intptr_t kWasDown = 1 << 30;
uint32_t ScanOf(intptr_t lParam) { return static_cast<uint32_t>((lParam >> 16) & 0xFF); }

// Developer red arm: the filter lets the drill's posted event key go by.
bool EventKeysOff() {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::event_bind_window_off);
    return on;
}

// A press of a user-bound event key is taken when no overlay surface captures input, the chat's typing bar is down and the
// game does not own text input; its auto-repeats are taken too and fire nothing. Only the press is recorded here; the event
// fires from a task posted to the game thread (ui/cheat_event_binds.h). It draws nothing, so whether the overlay came up is
// not asked. The cheap question first: with no bound key live, nothing after it is asked. The cheat drill's posted key is
// counted.
bool TakeEventKey(unsigned msg, uintptr_t wParam, intptr_t lParam) {
    namespace binds = ui::cheat_panes;
    namespace owner = coop::input::input_owner;
    if (msg != WM_KEYDOWN && msg != WM_SYSKEYDOWN) return false;
    const auto vk = static_cast<uint16_t>(wParam);
    const bool drill = vk != 0 && binds::DrillPost() == vk;
    const bool taken = !(drill && EventKeysOff()) && binds::EventBindsLive() && !ui::imgui_overlay::HoldsInput() &&
                       !ui::chat_bar::IsOpen() && !ui::pause_menu_state::IsPauseMenuOpen() &&
                       (drill ? owner::KeyFreeOfTextOwner(vk) : owner::MayTakeKey(vk)) &&
                       binds::TryTriggerEventBind(vk, (lParam & kWasDown) != 0);
    if (drill) binds::CountDrillPost(taken);
    return taken;
}

std::atomic<bool> g_drillForeground{false};   // a drill's: the chat key does not ask for the foreground window

// The gate that keeps the chat key from opening the typing bar, in the order the key asks them; null when none does. The
// key opens the bar on exactly this answer, so a name it gives is the gate in the way.
const char* ChatOpenGate(bool ignoreForeground) {
    if (ui::imgui_overlay::HoldsInput()) return "a surface holds input";
    if (ui::chat_bar::IsOpen()) return "the chat bar is already open";
    if (ui::native_surface::ModalShown()) return "a dialog or window of the mod is up";
    if (ui::pause_menu_state::IsPauseMenuOpen()) return "the pause menu is open";
    if (!ignoreForeground && !g_drillForeground.load() && !coop::input::input_owner::IsForeground())
        return "this process's window is not the foreground window";
    if (!coop::input::input_owner::KeyFreeOfTextOwner(ui::overlay_hotkeys::kChatVk)) return "the game or a menu owns text input";
    if (!coop::chat_sync::SessionActive()) return "no coop session is active";
    return nullptr;
}

// The chat key opens the typing bar. While the press that opened it is held, its auto-repeats and the characters it types
// are taken too, so the bar does not start with a "t". A character is told by the key's scan code, whatever letter the
// keyboard layout gives the key. Window procedure's thread, as all below.
bool g_chatKeyHeld = false;
uint32_t g_chatKeyScan = 0;

bool TakeChatKey(unsigned msg, uintptr_t wParam, intptr_t lParam) {
    constexpr unsigned kVk = ui::overlay_hotkeys::kChatVk;
    switch (msg) {
        case WM_KILLFOCUS:   // the release of a held key goes to another window
            g_chatKeyHeld = false;
            return false;
        case WM_KEYUP:
        case WM_SYSKEYUP:
            if (wParam == kVk) g_chatKeyHeld = false;
            return false;
        case WM_CHAR:
            return g_chatKeyHeld && ScanOf(lParam) == g_chatKeyScan;
        case WM_KEYDOWN:
            break;
        default:
            return false;
    }
    if (wParam != kVk) return false;
    if ((lParam & kWasDown) == 0) g_chatKeyHeld = false;   // a new press
    if (g_chatKeyHeld) return true;
    if (ChatOpenGate(false) != nullptr) return false;
    if (coop::dev::input_focus_probe::IsArmed())
        ui::overlay_diag::NoteKeyMsg(msg, wParam, "SWALLOWED by the T-chat hotkey",
                                     {ui::imgui_overlay::HoldsInput(), ui::chat_bar::IsOpen(),
                                      ui::pause_menu_state::IsPauseMenuOpen()});
    ui::chat_bar::Open();
    g_chatKeyHeld = true;
    g_chatKeyScan = ScanOf(lParam);
    return true;
}

bool Body(void* hwnd, unsigned msg, uintptr_t wParam, intptr_t lParam, intptr_t& result) {
    ui::overlay_diag::NoteWndProcMsg(msg);
    ui::overlay_diag::NoteWndProcThread();
    ui::native_pointer::OnWindowMessage(msg, wParam, lParam);
    if (msg == WM_SIZE) ue_wrap::game_thread::Post([] { ui::chat_lines::OnViewportResized(); });
    if (ui::native_keys::OnWindowMessage(msg, wParam, lParam) || TakeEventKey(msg, wParam, lParam) ||
        TakeChatKey(msg, wParam, lParam)) {
        result = 0;
        return true;
    }
    // F1 closes the typing bar and goes on to the overlay, which opens its menu.
    if (msg == WM_KEYDOWN && wParam == ui::overlay_hotkeys::kMenuVk && (lParam & kWasDown) == 0 && ui::chat_bar::IsOpen())
        ui::chat_bar::Close();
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

void SetDrillForeground(bool on) { g_drillForeground.store(on); }

std::string ChatOpenBlocker(bool ignoreForeground) {
    const char* gate = ChatOpenGate(ignoreForeground);
    if (!gate) return std::string();
    std::string out = gate;
    if (ui::imgui_overlay::HoldsInput()) out += " (" + ui::imgui_overlay::CaptureOwners() + ")";
    return out;
}

void Init() { coop::input::game_window_proc::SetMessageFilter(&OnMessage); }

}  // namespace ui::window_filter
