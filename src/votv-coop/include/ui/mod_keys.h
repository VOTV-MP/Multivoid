// ui/mod_keys.h -- the keys Multivoid itself takes or watches, and what each does. Each has a config row and a line
// in the game's Binds screen. The menu, chat and screenshot keys are held here as codes the window's filter reads; the
// voice keys and the ping key are read from their own modules. A key bound to an event may be none of these: the pane asks
// which Multivoid function holds a key, and refuses it; a bind saved on the ping's or the screenshot's key is kept.

#pragma once

#include <cstdint>
#include <string>

namespace ui::mod_keys {

// Once at boot, before the window filter is set: the three codes below follow their rows (chat.key, ui.menu_key,
// ui.screenshot_key) from here on. Game thread.
void SubscribeRows();

// The Windows virtual-key code of the key, 0 for none: one atomic load, since the window's filter asks for every message.
// The menu and chat keys always have one (an empty value is the default); the screenshot key may have none. Any thread.
unsigned MenuVk();        // opens the Tools window and the server list (ui/menu_key)
unsigned ChatVk();        // opens the chat's typing bar
unsigned ScreenshotVk();  // saves a picture of the game's window

enum class Function : uint8_t { None, Menu, Chat, PushToTalk, Whisper, MicMute, CloseWindow, Radio, Ping, Screenshot };

// The Multivoid function `vk` is, with `mods` held (coop/input/game_key_use kCtrl | kShift | kAlt): these keys ignore the
// modifiers, and Alt+F4 is the window's own close, which Windows takes and a swallowed press would stop; None when it is
// free. The ping's key is asked after those, and the
// screenshot's after the ping's: neither takes its press, so a key another function holds is that function's.
// Reads the rows, so game thread or any thread that may read config.
Function FunctionOnKey(uint16_t vk, uint8_t mods);

// The menu key's name as a sentence to the player says it ("F1").
std::string MenuKeyName();

// The function's plain English name, for logs and the drill ("chat", "radio").
const char* Name(Function f);

// The key's short name ("F1", "K", "Num5"), for logs and the event pane.
std::string KeyShortName(uint16_t vk);

}  // namespace ui::mod_keys
