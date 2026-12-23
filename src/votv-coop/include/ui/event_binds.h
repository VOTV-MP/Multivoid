// ui/event_binds.h -- the keys bound to events in the Tools window's Events tab (ui/host_tools/
// host_tools_event_pane draws them; this is the half that stores, judges and fires the binds). The window procedure only
// RECORDS a press, on whatever thread it runs: HandleEventBindCapture takes the key a Bind click waits for,
// TryTriggerEventBind recognises a press of a bound key. True means the key is taken (not passed on). Judging a new key
// against the game's own keys and Multivoid's, and the event's fire, run on the game thread (ue_wrap/core/game_thread
// Post). The window, which begins a catch, ends it when it closes.

#pragma once

#include "coop/input/game_key_use.h"
#include "coop/subscription/subscriber_list.h"
#include "ui/mod_keys.h"

#include <cstdint>
#include <string>
#include <unordered_map>

namespace ui::event_binds {

// What the binds show changed: a key bound, cleared or refused, a catch begun or ended, the saved binds judged or given
// up. Raised on the game thread from a task of its own, so no writer's lock or thread is the subscriber's.
extern coop::subscription::SubscriberList<> bindsChanged;

// A key message while a catch runs: every key-down is the catch's (Escape and the cheat menu's key cancel it). False when none
// runs or the message is no key-down.
bool HandleEventBindCapture(unsigned msg, uintptr_t wParam, intptr_t lParam);
// Ends the running catch.
void CancelEventBindCapture();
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
void BeginEventBindCapture(const char* eventName);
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
// Whether a saved bind sits on the key `vk`, whatever its modifiers, this player's rights or whether the binds are
// judged yet: what a key row asks before it takes a key, so that taking it can remove no bind.
bool SavedBindOnKey(uint16_t vk);

// [dev] Every bind as ui.event_binds writes it, and that text put back whole: a drill that binds leaves the player's own
// binds as it found them.
std::string DevSaveBinds();
void DevRestoreBinds(const std::string& saved);

// Why the last key was not bound, as data for the pane to word (the pane's language is the render thread's).
struct BindRefusal {
    coop::input::game_key_use::Kind kind = coop::input::game_key_use::Kind::Free;   // the game's key refused; Free: not that
    ui::mod_keys::Function ours = ui::mod_keys::Function::None;       // a Multivoid key refused; None: not that
    bool Active() const {
        return kind != coop::input::game_key_use::Kind::Free || ours != ui::mod_keys::Function::None || needsCtrl;
    }
    bool needsCtrl = false;  // a dangerous event, bound without Ctrl held (its button asks first, its key cannot)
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

}  // namespace ui::event_binds
