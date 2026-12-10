// ui/cheat_event_binds.h -- the keys bound to events in the Events pane (ui/cheat_events_pane draws the pane; this is the
// half that stores, judges and fires the binds). The window procedure only RECORDS a press, on whatever thread it runs:
// HandleEventBindCapture takes the key a Bind click waits for, TryTriggerEventBind recognises a press of a bound key. True
// means the key is taken (not passed on). Judging a new key against the game's own keys and Multivoid's, and the event's
// fire, run on the game thread (ue_wrap/core/game_thread Post).

#pragma once

#include "coop/input/game_key_use.h"
#include "ui/overlay_hotkeys.h"

#include <cstdint>
#include <string>
#include <unordered_map>

namespace ui::cheat_panes {

bool HandleEventBindCapture(unsigned msg, uintptr_t wParam, intptr_t lParam);
void CancelEventBindCapture();
bool TryTriggerEventBind(uint16_t vk);

// The same two with the key and its modifiers (coop/input/game_key_use kCtrl | kShift | kAlt) given, which the two above
// read from the keyboard: the Bind button, the right-click clear, and the cheat drill's injected presses call these.
void BeginEventBindCapture(const char* eventName);
void ClearEventBind(const char* eventName);
bool RecordEventBindKey(uint16_t vk, uint8_t mods);
bool PressEventBindKey(uint16_t vk, uint8_t mods);

// What the event keybinds have done, for the cheat drill: binds taken and refused, bound-key fires and how many of them
// ran off the game thread; the key an event is bound to ("" when none); the game's actions the last refused key is on.
struct EventBindStats {
    uint32_t accepted = 0;
    uint32_t refused = 0;
    uint32_t fired = 0;
    uint32_t firedOffGameThread = 0;
};
EventBindStats ReadEventBindStats();
std::string EventBindText(const char* eventName);
std::string EventBindRefusedActions();

// Why the last key was not bound, as data for the pane to word (the pane's language is the render thread's).
struct BindRefusal {
    coop::input::game_key_use::Kind kind = coop::input::game_key_use::Kind::Free;   // the game's key refused; Free: not that
    ui::overlay_hotkeys::Function ours = ui::overlay_hotkeys::Function::None;       // a Multivoid key refused; None: not that
    bool Active() const {
        return kind != coop::input::game_key_use::Kind::Free || ours != ui::overlay_hotkeys::Function::None;
    }
    bool wasSaved = false;   // a saved bind removed at load, not a key just pressed
    std::string eventName;
    std::string keyText;
    std::string baseKeyText;
    coop::input::game_key_use::Verdict why;
};

// What the pane draws of the binds, read once a frame: each bound event's key as text, the event a Bind click waits on
// (empty when none), and the last refusal. Loads the saved binds on its first call. Render thread.
struct BindView {
    std::unordered_map<std::string, std::string> keyText;
    std::string capturing;
    BindRefusal refusal;
};
BindView ReadBindView();

}  // namespace ui::cheat_panes
