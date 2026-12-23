// ui/window_filter.cpp -- see ui/window_filter.h.

#include "ui/window_filter.h"

#include "coop/comms/chat_sync.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/input_focus_probe.h"
#include "coop/dev/solo_tilde_drill.h"
#include "coop/input/game_window_proc.h"
#include "coop/input/input_owner.h"
#include "coop/voice/voice_keys.h"
#include "ui/chat/chat_bar.h"
#include "ui/chat/chat_lines.h"
#include "ui/host_tools/event_binds.h"
#include "ui/imgui_overlay.h"
#include "ui/menu_key.h"
#include "ui/native_keys.h"
#include "ui/native_pointer.h"
#include "ui/native_surface.h"
#include "ui/overlay_diag.h"
#include "ui/overlay_hotkeys.h"
#include "ui/pause_menu_state.h"
#include "ui/ping_key.h"
#include "ue_wrap/core/game_thread.h"

#include <windows.h>

#include <atomic>

#include <cstdint>

namespace ui::window_filter {
namespace {

std::atomic<bool> g_drillForeground{false};   // a drill's: a key does not ask for the foreground window

}  // namespace

const char* OpenGate(unsigned vk, bool ignoreForeground) {
    if (ui::imgui_overlay::HoldsInput()) return "a surface holds input";
    if (ui::chat_bar::IsOpen()) return "the chat bar is already open";
    if (ui::native_surface::ModalShown()) return "a dialog or window of the mod is up";
    if (ui::pause_menu_state::IsPauseMenuOpen()) return "the pause menu is open";
    if (!ignoreForeground && !g_drillForeground.load() && !coop::input::input_owner::IsForeground())
        return "this process's window is not the foreground window";
    if (!coop::input::input_owner::KeyFreeOfTextOwner(vk)) return "the game or a menu owns text input";
    if (!coop::chat_sync::SessionActive()) return "no coop session is active";
    return nullptr;
}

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

// Developer red arm: the filter does not ask whether a window or dialog of ours is up for the drill's posted event key.
bool EventModalCheckOff() {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::event_bind_modal_check_off);
    return on;
}

// A press of a user-bound event key is taken when no overlay surface captures input, no window or dialog of ours is up,
// the chat's typing bar is down and the game does not own text input; its auto-repeats are taken too and fire nothing.
// Only the press is recorded here; the event fires from a task posted to the game thread (ui/host_tools/event_binds.h). It draws
// nothing, so whether the overlay came up is not asked. The cheap question first: with no bound key live, nothing after it
// is asked. The cheat drill's posted key is counted.
bool TakeEventKey(unsigned msg, uintptr_t wParam, intptr_t lParam) {
    namespace binds = ui::host_tools::event_binds;
    namespace owner = coop::input::input_owner;
    if (msg != WM_KEYDOWN && msg != WM_SYSKEYDOWN) return false;
    const auto vk = static_cast<uint16_t>(wParam);
    const bool drill = vk != 0 && binds::DrillPost() == vk;
    const bool taken = !(drill && EventKeysOff()) && binds::EventBindsLive() && !ui::imgui_overlay::HoldsInput() &&
                       ((drill && EventModalCheckOff()) || !ui::native_surface::ModalShown()) &&
                       !ui::chat_bar::IsOpen() && !ui::pause_menu_state::IsPauseMenuOpen() &&
                       (drill ? owner::KeyFreeOfTextOwner(vk) : owner::MayTakeKey(vk)) &&
                       binds::TryTriggerEventBind(vk, (lParam & kWasDown) != 0);
    if (drill) binds::CountDrillPost(taken);
    return taken;
}

// The key a Bind click waits for (ui/host_tools/event_binds). It is asked before everything that takes a key: a Modal's sink
// takes Escape and Enter, so asked after it, Escape would close the window instead of cancelling the catch. The press it
// took keeps its auto-repeats and the characters it types until its release. Window procedure's thread.
bool g_caughtKeyHeld = false;
uint32_t g_caughtKeyScan = 0;

bool TakeCaughtKey(unsigned msg, uintptr_t wParam, intptr_t lParam) {
    switch (msg) {
        case WM_KILLFOCUS:   // the key would be pressed in another window: the catch ends
            g_caughtKeyHeld = false;
            ui::host_tools::event_binds::CancelEventBindCapture();
            return false;
        case WM_KEYUP:
        case WM_SYSKEYUP:
            if (ScanOf(lParam) == g_caughtKeyScan) g_caughtKeyHeld = false;
            return false;
        case WM_CHAR:
        case WM_SYSCHAR:
            return g_caughtKeyHeld && ScanOf(lParam) == g_caughtKeyScan;
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            break;
        default:
            return false;
    }
    if ((lParam & kWasDown) == 0) g_caughtKeyHeld = false;   // a new press
    if (g_caughtKeyHeld && ScanOf(lParam) == g_caughtKeyScan) return true;
    if (!ui::host_tools::event_binds::HandleEventBindCapture(msg, wParam, lParam)) return false;
    g_caughtKeyHeld = true;
    g_caughtKeyScan = ScanOf(lParam);
    return true;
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
    if (OpenGate(ui::overlay_hotkeys::kChatVk, false) != nullptr) return false;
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
    coop::voice_keys::OnWindowMessage(msg, wParam, lParam);   // before anything takes a message; it takes none
    if (msg == WM_SIZE) ue_wrap::game_thread::Post([] { ui::chat_lines::OnViewportResized(); });
    if (TakeCaughtKey(msg, wParam, lParam) || ui::native_keys::OnWindowMessage(msg, wParam, lParam)) {
        result = 0;
        return true;
    }
    // A key bound to an event and the chat key go first; the ping only looks at what they leave, and takes nothing.
    if (TakeEventKey(msg, wParam, lParam)) {
        ui::ping_key::OnKeyTaken(msg, wParam, lParam, "an event");
        result = 0;
        return true;
    }
    if (TakeChatKey(msg, wParam, lParam)) {
        ui::ping_key::OnKeyTaken(msg, wParam, lParam, ui::overlay_hotkeys::Name(ui::overlay_hotkeys::Function::Chat));
        result = 0;
        return true;
    }
    if (ui::menu_key::OnWindowMessage(msg, wParam, lParam, g_drillForeground.load())) {
        ui::ping_key::OnKeyTaken(msg, wParam, lParam, ui::overlay_hotkeys::Name(ui::overlay_hotkeys::Function::Menu));
        result = 0;
        return true;
    }
    ui::ping_key::OnWindowMessage(msg, wParam, lParam, &OpenGate);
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
    const char* gate = OpenGate(ui::overlay_hotkeys::kChatVk, ignoreForeground);
    if (!gate) return std::string();
    std::string out = gate;
    if (ui::imgui_overlay::HoldsInput()) out += " (" + ui::imgui_overlay::CaptureOwners() + ")";
    return out;
}

void Init() { coop::input::game_window_proc::SetMessageFilter(&OnMessage); }

}  // namespace ui::window_filter
