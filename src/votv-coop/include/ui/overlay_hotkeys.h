// ui/overlay_hotkeys.h -- the keys Multivoid itself takes, and what each does. The overlay's window procedure dispatches
// four of them with no config row (the menu, the player list, the chat, the voice panel), which are named here once and
// read by that dispatch and by the question below; the four voice keys have rows (voice.ptt_key, voice.radio_ptt_key,
// voice.whisper_key, voice.mute_key) and are read from them. A key bound to an event may be none of these: the pane asks which Multivoid
// function holds a key, and refuses it.

#pragma once

#include <cstdint>

namespace ui::overlay_hotkeys {

// Windows virtual-key codes (static_asserted against windows.h in overlay_hotkeys.cpp).
constexpr unsigned kMenuVk = 0x70;        // VK_F1: toggles the menu
constexpr unsigned kPlayerListVk = 0xC0;  // VK_OEM_3, the tilde key: the player list
constexpr unsigned kChatVk = 'T';         // opens the chat input
constexpr unsigned kVoicePanelVk = 'V';   // toggles the voice panel

enum class Function : uint8_t { None, Menu, PlayerList, Chat, VoicePanel, PushToTalk, Whisper, MicMute, CloseWindow, Radio };

// The Multivoid function `vk` is, with `mods` held (coop/input/game_key_use kCtrl | kShift | kAlt): the overlay's keys
// ignore the modifiers, and Alt+F4 is the window's own close, which Windows takes and a swallowed press would stop; None
// when it is free.
// Reads the voice rows, so game thread or any thread that may read config.
Function FunctionOnKey(uint16_t vk, uint8_t mods);

// The function's plain English name, for logs and the drill ("chat", "player list").
const char* Name(Function f);

}  // namespace ui::overlay_hotkeys
