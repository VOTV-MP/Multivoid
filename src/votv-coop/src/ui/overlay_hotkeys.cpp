// ui/overlay_hotkeys.cpp -- see ui/overlay_hotkeys.h.

#include "ui/overlay_hotkeys.h"

#include "coop/comms/ping.h"
#include "coop/input/game_key_use.h"
#include "coop/voice/voice_chat.h"
#include "l10n/mark.h"

#include <windows.h>

namespace ui::overlay_hotkeys {

static_assert(kMenuVk == VK_F1 && kPlayerListVk == VK_OEM_3, "the overlay's key codes are the Windows ones");

Function FunctionOnKey(uint16_t vk, uint8_t mods) {
    if (vk == VK_F4 && (mods & coop::input::game_key_use::kAlt) != 0) return Function::CloseWindow;
    switch (vk) {
        case kMenuVk: return Function::Menu;
        case kPlayerListVk: return Function::PlayerList;
        case kChatVk: return Function::Chat;
        case kVoicePanelVk: return Function::VoicePanel;
        default: break;
    }
    if (vk == coop::voice_chat::PttKey()) return Function::PushToTalk;
    if (vk == coop::voice_chat::WhisperKey()) return Function::Whisper;
    if (vk == coop::voice_chat::MuteKey()) return Function::MicMute;
    // The ping key, unless it is the tap of Alt alone: Alt held with a key is no ping.
    if (vk != VK_MENU && vk == coop::ping::KeyVk()) return Function::Ping;
    return Function::None;
}

const char* Name(Function f) {
    switch (f) {
        case Function::Menu: return "menu";
        case Function::PlayerList: return "player list";
        case Function::Chat: return "chat";
        case Function::VoicePanel: return "voice panel";
        case Function::PushToTalk: return "push-to-talk";
        case Function::Whisper: return "whisper";
        case Function::MicMute: return "microphone mute";
        case Function::Ping: return "ping";
        case Function::CloseWindow: return "closing the window";
        default: return "";
    }
}

const char* Purpose(Function f) {
    switch (f) {
        case Function::Menu: return L10N_MARK("opening this menu");
        case Function::PlayerList: return L10N_MARK("the player list");
        case Function::Chat: return L10N_MARK("chat");
        case Function::VoicePanel: return L10N_MARK("the voice panel");
        case Function::PushToTalk: return L10N_MARK("push-to-talk");
        case Function::Whisper: return L10N_MARK("whispering");
        case Function::MicMute: return L10N_MARK("muting the microphone");
        case Function::Ping: return L10N_MARK("pinging");
        default: return "";
    }
}

}  // namespace ui::overlay_hotkeys
