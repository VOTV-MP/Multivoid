// ui/window_filter.cpp -- see ui/window_filter.h.

#include "ui/window_filter.h"

#include "coop/comms/chat_sync.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/input_focus_probe.h"
#include "coop/dev/solo_tilde_drill.h"
#include "coop/input/game_window_proc.h"
#include "coop/input/input_owner.h"
#include "coop/input/key_message.h"
#include "coop/voice/voice_keys.h"
#include "ui/camera_key.h"
#include "ui/chat/chat_bar.h"
#include "ui/chat/chat_lines.h"
#include "ui/event_binds.h"
#include "ui/menu_key.h"
#include "ui/native_keys.h"
#include "ui/native_pointer.h"
#include "ui/native_surface.h"
#include "ui/mod_keys.h"
#include "ui/pause_menu_state.h"
#include "ui/ping_key.h"
#include "ui/screenshot_key.h"
#include "ue_wrap/core/game_thread.h"

#include <windows.h>

#include <atomic>

#include <cstdint>

namespace ui::window_filter {

coop::subscription::SubscriberList<> cameToFront{"window_filter::cameToFront"};

namespace {

std::atomic<bool> g_drillForeground{false};   // a drill's: a key does not ask for the foreground window

}  // namespace

const char* OpenGate(unsigned vk, bool ignoreForeground) {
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

// lParam of a key and character message: bit 29 of a system key says Alt is down, bit 30 that the key was already down (an
// auto-repeat), bits 16-23 are the key's scan code.
constexpr intptr_t kAltHeld = 1 << 29;
constexpr intptr_t kWasDown = 1 << 30;
uint32_t ScanOf(intptr_t lParam) { return static_cast<uint32_t>((lParam >> 16) & 0xFF); }

// The press of a key taken from the game: its auto-repeats and the characters it types are taken with it, until its
// release. Told by the scan code, whatever letter the keyboard layout gives the key. Window procedure's thread, as all below.
struct TakenPress {
    bool held = false;
    uint32_t scan = 0;

    void Take(intptr_t lParam) {
        held = true;
        scan = ScanOf(lParam);
    }

    // Whether this message is a repeat or a character of the taken press.
    bool Owns(unsigned msg, intptr_t lParam) {
        if (msg == WM_KILLFOCUS) held = false;   // the release goes to another window
        if (!held || ScanOf(lParam) != scan) return false;
        switch (msg) {
            case WM_KEYUP:
            case WM_SYSKEYUP:
                held = false;
                return false;
            case WM_KEYDOWN:
            case WM_SYSKEYDOWN:
                if ((lParam & kWasDown) == 0) held = false;   // a new press
                return held;
            case WM_CHAR:
            case WM_SYSCHAR:
                return true;
            default:
                return false;
        }
    }
};

// The key a fresh press of the key `code` names (which side of Shift, Ctrl or Alt), or 0 when the message is none. A press with
// Alt held is the system's (Alt+F4, Alt+Tab) and no key of ours, unless Alt is the key.
int PressOf(unsigned code, unsigned msg, uintptr_t wParam, intptr_t lParam) {
    namespace keys = coop::input::key_message;
    if (msg != WM_KEYDOWN && msg != WM_SYSKEYDOWN) return 0;
    const int vk = keys::EdgeOf(msg, wParam, lParam).vk;   // 0 for a repeat
    if (!keys::Names(static_cast<int>(code), vk)) return 0;
    if (msg == WM_SYSKEYDOWN && (lParam & kAltHeld) != 0 && vk != VK_LMENU && vk != VK_RMENU) return 0;
    return vk;
}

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

// A press of a user-bound event key is taken when no window or dialog of ours is up, the chat's typing bar is down and
// the game does not own text input; its auto-repeats are taken too and fire nothing. Only the press is recorded here; the
// event fires from a task posted to the game thread (ui/event_binds.h). The cheap question first: with no bound key live,
// nothing after it is asked. The cheat drill's posted key is counted.
bool TakeEventKey(unsigned msg, uintptr_t wParam, intptr_t lParam) {
    namespace binds = ui::event_binds;
    namespace owner = coop::input::input_owner;
    if (msg != WM_KEYDOWN && msg != WM_SYSKEYDOWN) return false;
    const auto vk = static_cast<uint16_t>(wParam);
    const bool drill = vk != 0 && binds::DrillPost() == vk;
    const bool taken = !(drill && EventKeysOff()) && binds::EventBindsLive() &&
                       ((drill && EventModalCheckOff()) || !ui::native_surface::ModalShown()) &&
                       !ui::chat_bar::IsOpen() && !ui::pause_menu_state::IsPauseMenuOpen() &&
                       (drill ? owner::KeyFreeOfTextOwner(vk) : owner::MayTakeKey(vk)) &&
                       binds::TryTriggerEventBind(vk, (lParam & kWasDown) != 0);
    if (drill) binds::CountDrillPost(taken);
    return taken;
}

// The key a Bind click waits for (ui/event_binds). It is asked before everything that takes a key: a Modal's sink
// takes Escape and Enter, so asked after it, Escape would close the window instead of cancelling the catch.
TakenPress g_caughtPress;

bool TakeCaughtKey(unsigned msg, uintptr_t wParam, intptr_t lParam) {
    if (msg == WM_KILLFOCUS) ui::event_binds::CancelEventBindCapture();   // the key would be pressed in another window
    if (g_caughtPress.Owns(msg, lParam)) return true;
    if (msg != WM_KEYDOWN && msg != WM_SYSKEYDOWN) return false;
    if (!ui::event_binds::HandleEventBindCapture(msg, wParam, lParam)) return false;
    g_caughtPress.Take(lParam);
    return true;
}

// The chat key opens the typing bar. Its press is taken whole, so the bar does not start with the letter it types.
TakenPress g_chatPress;

bool TakeChatKey(unsigned msg, uintptr_t wParam, intptr_t lParam) {
    if (g_chatPress.Owns(msg, lParam)) return true;
    const int vk = PressOf(ui::mod_keys::ChatVk(), msg, wParam, lParam);
    if (vk == 0 || OpenGate(static_cast<unsigned>(vk), false) != nullptr) return false;
    if (coop::dev::input_focus_probe::IsArmed())
        coop::dev::input_focus_probe::NoteKeyMsg(msg, wParam, "SWALLOWED by the chat key",
                                     {ui::chat_bar::IsOpen(), ui::pause_menu_state::IsPauseMenuOpen()});
    ui::chat_bar::Open();
    g_chatPress.Take(lParam);
    return true;
}

// The two menu keys (ui/menu_key): the cheat menu's acts in a world, the server list's in the main menu, and both may be
// one key. A press it takes is taken whole, as the chat key's is.
TakenPress g_menuPress;

bool TakeMenuKey(unsigned msg, uintptr_t wParam, intptr_t lParam) {
    if (g_menuPress.Owns(msg, lParam)) return true;
    int vk = PressOf(ui::mod_keys::MenuVk(), msg, wParam, lParam);
    if (vk == 0) vk = PressOf(ui::mod_keys::CheatMenuVk(), msg, wParam, lParam);
    if (vk == 0 || !ui::menu_key::OnPress(static_cast<unsigned>(vk), g_drillForeground.load())) return false;
    g_menuPress.Take(lParam);
    return true;
}

// The free camera's key (ui/camera_key). A press it takes is taken whole, as the chat key's is.
TakenPress g_cameraPress;

bool TakeCameraKey(unsigned msg, uintptr_t wParam, intptr_t lParam) {
    if (g_cameraPress.Owns(msg, lParam)) return true;
    const int vk = PressOf(ui::mod_keys::CameraVk(), msg, wParam, lParam);
    if (vk == 0 || !ui::camera_key::OnPress(static_cast<unsigned>(vk))) return false;
    g_cameraPress.Take(lParam);
    return true;
}

// The window's activation: a click or a switch that brings it to the front is told once, until it has left the front.
// Window procedure's thread.
bool g_inFront = false;

void NoteActivation(unsigned msg, uintptr_t wParam) {
    if (msg != WM_ACTIVATE) return;
    const bool front = LOWORD(wParam) != WA_INACTIVE;
    if (front && !g_inFront) ue_wrap::game_thread::Post([] { cameToFront.Call(); });
    g_inFront = front;
}

bool Body(unsigned msg, uintptr_t wParam, intptr_t lParam, intptr_t& result) {
    coop::dev::input_focus_probe::NoteWndProcThread();
    ui::native_pointer::OnWindowMessage(msg, wParam, lParam);
    coop::voice_keys::OnWindowMessage(msg, wParam, lParam);   // before anything takes a message; it takes none
    ui::screenshot_key::OnWindowMessage(msg, wParam, lParam);   // so is this: a picture of a menu or a window of ours too
    if (msg == WM_SIZE) ue_wrap::game_thread::Post([] { ui::chat_lines::OnViewportResized(); });
    NoteActivation(msg, wParam);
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
        ui::ping_key::OnKeyTaken(msg, wParam, lParam, ui::mod_keys::Name(ui::mod_keys::Function::Chat));
        result = 0;
        return true;
    }
    if (TakeMenuKey(msg, wParam, lParam)) {
        ui::ping_key::OnKeyTaken(msg, wParam, lParam, ui::mod_keys::Name(ui::mod_keys::Function::CheatMenu));
        result = 0;
        return true;
    }
    if (TakeCameraKey(msg, wParam, lParam)) {
        ui::ping_key::OnKeyTaken(msg, wParam, lParam, ui::mod_keys::Name(ui::mod_keys::Function::Freecam));
        result = 0;
        return true;
    }
    ui::ping_key::OnWindowMessage(msg, wParam, lParam, &OpenGate);
    if (coop::dev::input_focus_probe::IsArmed())
        coop::dev::input_focus_probe::NoteKeyMsg(msg, wParam, "passed to the GAME",
                                                 {ui::chat_bar::IsOpen(), ui::pause_menu_state::IsPauseMenuOpen()});
    return false;
}

// The drill that asks what is done with the tilde key (coop/dev/solo_tilde_drill.h) is the one reader of the watched key: one
// relaxed load per message, zero while the drill is off. A probe, not a feature.
bool OnMessage(void* /*hwnd*/, unsigned msg, uintptr_t wParam, intptr_t lParam, intptr_t& result) {
    namespace drill = coop::dev::solo_tilde_drill;
    const unsigned watched = drill::WatchedVk();
    const bool probe = watched != 0 && msg == WM_KEYDOWN && wParam == watched;
    if (probe) drill::CountMet();
    const bool kept = (probe && drill::RedKeep()) || Body(msg, wParam, lParam, result);
    if (probe && kept) drill::CountKept();
    return kept;
}

}  // namespace

void SetDrillForeground(bool on) { g_drillForeground.store(on); }

std::string ChatOpenBlocker(bool ignoreForeground) {
    const char* gate = OpenGate(ui::mod_keys::ChatVk(), ignoreForeground);
    return gate ? std::string(gate) : std::string();
}

void Init() { coop::input::game_window_proc::SetMessageFilter(&OnMessage); }

}  // namespace ui::window_filter
