// ui/overlay_hotkeys.h -- the keys Multivoid itself takes, and what each does. The window's filter takes three of them
// with no config row (the menu and the voice panel in ui/imgui_overlay, the chat in ui/window_filter), which are named here
// once and read by those two and by the question below; the four voice keys have rows (voice.ptt_key, voice.radio_ptt_key,
// voice.whisper_key, voice.mute_key) and are read from them. A key bound to an event may be none of these: the pane asks which Multivoid
// function holds a key, and refuses it.

#pragma once

#include <cstdint>

namespace ui::overlay_hotkeys {

// Windows virtual-key codes (static_asserted against windows.h in overlay_hotkeys.cpp).
constexpr unsigned kMenuVk = 0x70;        // VK_F1: toggles the menu
constexpr unsigned kChatVk = 'T';         // opens the chat's typing bar
constexpr unsigned kVoicePanelVk = 'V';   // toggles the voice panel

enum class Function : uint8_t { None, Menu, Chat, VoicePanel, PushToTalk, Whisper, MicMute, CloseWindow, Radio };

// The Multivoid function `vk` is, with `mods` held (coop/input/game_key_use kCtrl | kShift | kAlt): the overlay's keys
// ignore the modifiers, and Alt+F4 is the window's own close, which Windows takes and a swallowed press would stop; None
// when it is free.
// Reads the voice rows, so game thread or any thread that may read config.
Function FunctionOnKey(uint16_t vk, uint8_t mods);

// The function's plain English name, for logs and the drill ("chat", "voice panel").
const char* Name(Function f);

}  // namespace ui::overlay_hotkeys
