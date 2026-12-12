// ui/overlay_hotkeys.cpp -- see ui/overlay_hotkeys.h.

#include "ui/overlay_hotkeys.h"

#include "coop/input/game_key_use.h"
#include "coop/voice/voice_chat.h"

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
    if (vk == coop::voice_chat::RadioKey()) return Function::Radio;
    if (vk == coop::voice_chat::WhisperKey()) return Function::Whisper;
    if (vk == coop::voice_chat::MuteKey()) return Function::MicMute;
    return Function::None;
}

const char* Name(Function f) {
    switch (f) {
        case Function::Menu: return "menu";
        case Function::PlayerList: return "player list";
        case Function::Chat: return "chat";
        case Function::VoicePanel: return "voice panel";
        case Function::PushToTalk: return "push-to-talk";
        case Function::Radio: return "radio";
        case Function::Whisper: return "whisper";
        case Function::MicMute: return "microphone mute";
        case Function::CloseWindow: return "closing the window";
        default: return "";
    }
}

}  // namespace ui::overlay_hotkeys
