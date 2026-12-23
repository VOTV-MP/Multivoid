// ui/mod_keys.h -- the keys Multivoid itself takes or watches, and what each does. Each has a config row and a line
// in the game's Binds screen. The server list's, cheat menu's, chat and screenshot keys are held here as codes the
// window's filter reads; the voice keys and the ping key are read from their own modules. A key bound to an event may be
// none of these: the pane asks which Multivoid function holds a key, and refuses it; a bind saved on the key of a
// function that gives way (GivesWayToBind) is kept.
//
// The cheats' keys (the cheat menu's and the free camera's) stand in Binds, and hold their key, only while cheats are on
// (CheatKeysShown). The server list listens in the main menu and the cheat menu in a world, so those two may stand on one
// key.

#pragma once

#include <cstdint>
#include <string>

namespace ui::mod_keys {

// Once at boot, before the window filter is set: the codes below follow their rows (chat.key, ui.menu_key,
// cheats.menu_key, cheats.camera_key, ui.screenshot_key) from here on. Game thread.
void SubscribeRows();

// The Windows virtual-key code of the key, 0 for none: one atomic load, since the window's filter asks for every message.
// The server list's, cheat menu's and chat keys always have one (an empty value is the default); the screenshot and
// camera keys may have none. Any thread.
unsigned MenuVk();        // opens the server list in the main menu (ui/menu_key)
unsigned CheatMenuVk();   // opens the Tools window, which is the cheat menu, in a world (ui/menu_key)
unsigned CameraVk();      // turns the free camera on and off (ui/camera_key)
unsigned ChatVk();        // opens the chat's typing bar
unsigned ScreenshotVk();  // saves a picture of the game's window

enum class Function : uint8_t {
    None, Menu, Chat, PushToTalk, Whisper, MicMute, CloseWindow, Radio, Ping, Screenshot, CheatMenu, Freecam
};

// The Multivoid function `vk` is, with `mods` held (coop/input/game_key_use kCtrl | kShift | kAlt): these keys ignore the
// modifiers, and Alt+F4 is the window's own close, which Windows takes and a swallowed press would stop; None when it is
// free. The ping's key is asked after those, and the screenshot's after the ping's: neither takes its press, so a key
// another function holds is that function's. The cheats' keys are asked last, and only while CheatKeysShown: they give way.
// `asker` is the function the question is asked for: the answer is among those that ever wait for a key at the same time
// as it does, the asker itself included. Game thread.
Function FunctionOnKey(uint16_t vk, uint8_t mods, Function asker = Function::None);

// Whether a bind saved on this function's key is kept, and takes its press: the ping, the screenshot and the cheats' keys.
bool GivesWayToBind(Function f);

// Whether the cheats' lines stand in Binds and their keys hold: in a gameplay world the switch itself (net.cheats), and
// elsewhere the switch as the Settings page shows it, which the probe answers. Game thread.
bool CheatKeysShown();
// The Settings page's reading of the switch (ui/mod_settings). Boot, before any question.
void SetSwitchProbe(bool (*shownOn)());

// The cheat menu key's and the camera key's names as a sentence to the player says them ("F1"). "" when a press of the key
// does not do the function: it has no key, another of the mod's functions is asked first on it, a saved event bind sits on
// it, or the cheats' keys do not hold (CheatKeysShown). Game thread.
std::string CheatMenuKeyName();
std::string CameraKeyName();
// Whether a saved event bind sits on a key (ui/event_binds). Boot, before any question.
void SetBindProbe(bool (*savedOnKey)(uint16_t vk));

// The function's plain English name, for logs and the drill ("chat", "radio").
const char* Name(Function f);

// The key's short name ("F1", "K", "Num5"), for logs and the event pane.
std::string KeyShortName(uint16_t vk);

}  // namespace ui::mod_keys
