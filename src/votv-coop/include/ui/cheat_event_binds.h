// ui/cheat_event_binds.h -- the keys bound to events in the Events pane (ui/cheat_events_pane draws the pane; this is the
// half that stores, judges and fires the binds). The window procedure only RECORDS a press, on whatever thread it runs:
// HandleEventBindCapture takes the key a Bind click waits for, TryTriggerEventBind recognises a press of a bound key. True
// means the key is taken (not passed on). Judging a new key against the game's own keys and Multivoid's, and the event's
// fire, run on the game thread (ue_wrap/core/game_thread Post). A catch belongs to the surface that began it, whose
// closing cancels it.

#pragma once

#include "coop/input/game_key_use.h"
#include "coop/subscription/subscriber_list.h"
#include "ui/overlay_hotkeys.h"

#include <cstdint>
#include <string>
#include <unordered_map>

namespace ui::cheat_panes {

// What the binds show changed: a key bound, cleared or refused, a catch begun or ended, the saved binds judged or given
// up. Raised on the game thread from a task of its own, so no writer's lock or thread is the subscriber's.
extern coop::subscription::SubscriberList<> bindsChanged;

// The surface that began a catch: the F1 menu or a native window.
enum class CaptureOwner : uint8_t { Menu, Window };

// A key message while a catch runs: every key-down is the catch's (Escape and F1 cancel it). False when none runs or the
// message is no key-down.
bool HandleEventBindCapture(unsigned msg, uintptr_t wParam, intptr_t lParam);
// Ends the running catch, whoever began it.
void CancelEventBindCapture();
// The surface `owner` closed: ends a catch it began, and no other's.
void CancelEventBindCaptureOf(CaptureOwner owner);
// `repeat`: the key is auto-repeating (WM_KEYDOWN bit 30); a held bound key is swallowed but fires once, at its first press.
bool TryTriggerEventBind(uint16_t vk, bool repeat);

// Whether any bound key can fire now: saved binds loaded, judged against the game's keys, and at least one bound. Two
// atomic reads once loaded, the window procedure's early-out before it asks anything dearer. Any thread.
bool EventBindsLive();

// The frame tail's tick (game thread): judges the saved binds against the game's keys, and when the game's key table cannot
// be read tries again each second, ten times, then leaves them off for the run and says so. A latched read when idle.
void TickEventBinds();

// The same two with the key and its modifiers (coop/input/game_key_use kCtrl | kShift | kAlt) given, which the two above
// read from the keyboard: the Bind button, the right-click clear, and the cheat drill's injected presses call these.
void BeginEventBindCapture(const char* eventName, CaptureOwner owner);
void ClearEventBind(const char* eventName);
bool RecordEventBindKey(uint16_t vk, uint8_t mods);
bool PressEventBindKey(uint16_t vk, uint8_t mods, bool repeat);

// What the event keybinds have done, for the cheat drill: binds taken and refused, bound-key fires and how many of them
// ran off the game thread; the key an event is bound to ("" when none); the game's actions the last refused key is on.
struct EventBindStats {
    uint32_t accepted = 0;
    uint32_t refused = 0;
    uint32_t fired = 0;
    uint32_t firedOffGameThread = 0;
    uint32_t postMet = 0;     // a drill's posted key as the window filter saw it, and how many of those it took
    uint32_t postTaken = 0;
};
EventBindStats ReadEventBindStats();

// The key a drill is about to post to the game window (the cheat drill's event key, the ping drill's Alt), 0 for none and
// whenever no drill is on (a relaxed load, any thread). ui/window_filter counts its press and, for it alone, does not ask
// whether the game's window is in front: the drill's window is nobody's focus.
void WatchDrillPost(uint16_t vk);
uint16_t DrillPost();
void CountDrillPost(bool taken);
std::string EventBindText(const char* eventName);
std::string EventBindRefusedActions();
// Whether a press of the key `vk` alone, with no modifier, is an event bind's on this peer: a live bind of an event this
// player may fire, which PressEventBindKey then takes.
bool EventBindOnKey(uint16_t vk);

// [dev] Every bind as ui.event_binds writes it, and that text put back whole: a drill that binds leaves the player's own
// binds as it found them.
std::string DevSaveBinds();
void DevRestoreBinds(const std::string& saved);

// Why the last key was not bound, as data for the pane to word (the pane's language is the render thread's).
struct BindRefusal {
    coop::input::game_key_use::Kind kind = coop::input::game_key_use::Kind::Free;   // the game's key refused; Free: not that
    ui::overlay_hotkeys::Function ours = ui::overlay_hotkeys::Function::None;       // a Multivoid key refused; None: not that
    bool Active() const {
        return kind != coop::input::game_key_use::Kind::Free || ours != ui::overlay_hotkeys::Function::None || needsCtrl;
    }
    bool needsCtrl = false;  // a dangerous event, bound without Ctrl held (the event's button asks for Ctrl+click)
    bool wasSaved = false;   // a saved bind removed at load, not a key just pressed
    std::string eventName;
    std::string keyText;
    std::string baseKeyText;
    coop::input::game_key_use::Verdict why;
};

// What the pane draws of the binds, read once a frame: each bound event's key as text, the event a Bind click waits on
// (empty when none), and the last refusal. Loads the saved binds on its first call. Any thread.
struct BindView {
    std::unordered_map<std::string, std::string> keyText;
    std::string capturing;
    BindRefusal refusal;
    bool checking = false;      // saved binds not yet judged against the game's keys: shown, not active
    bool unavailable = false;   // the game's keys never read: the saved binds are off for this run
};
BindView ReadBindView();

}  // namespace ui::cheat_panes
