// ui/mod_keys.cpp -- see ui/mod_keys.h.

#include "ui/mod_keys.h"

#include "coop/comms/ping.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/input/game_key_use.h"
#include "coop/input/key_token.h"
#include "coop/voice/voice_chat.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <atomic>
#include <cstdio>

namespace ui::mod_keys {
namespace {

namespace CR = coop::config_registry;

std::atomic<unsigned> g_menuVk{0};
std::atomic<unsigned> g_chatVk{0};
std::atomic<unsigned> g_screenshotVk{0};

// The code a key row holds. `emptyIsDefault`: the function cannot be left without a key, so a value that names none,
// empty or not, is the row's default.
unsigned CodeOf(const CR::StringRow& row, bool emptyIsDefault) {
    const int code = coop::input::key_token::KeyOfToken(coop::config::ResolveString(row));
    if (code == 0 && emptyIsDefault) return static_cast<unsigned>(coop::input::key_token::KeyOfToken(row.row->defS));
    return static_cast<unsigned>(code);
}
unsigned MenuCode() { return CodeOf(CR::rows::ui_menu_key, true); }
unsigned ChatCode() { return CodeOf(CR::rows::chat_key, true); }
unsigned ScreenshotCode() { return CodeOf(CR::rows::ui_screenshot_key, false); }

// Says, once for each such value, that a row that cannot be empty holds one that names no key. Game thread.
void SayUnreadable(const CR::StringRow& row, std::string& said) {
    const std::string value = coop::config::ResolveString(row);
    if (value.empty() || coop::input::key_token::KeyOfToken(value) != 0) {
        said.clear();
        return;
    }
    if (value == said) return;
    said = value;
    UE_LOGW("mod_keys: %s holds '%s', which names no key; its default is used", row.row->key,
            ue_wrap::log::Text(value).c_str());
}

void OnKeyRowChanged() {
    static std::string saidMenu, saidChat;
    SayUnreadable(CR::rows::ui_menu_key, saidMenu);
    SayUnreadable(CR::rows::chat_key, saidChat);
    g_menuVk.store(MenuCode(), std::memory_order_release);
    g_chatVk.store(ChatCode(), std::memory_order_release);
    g_screenshotVk.store(ScreenshotCode(), std::memory_order_release);
}

}  // namespace

void SubscribeRows() {
    coop::config::Subscribe(CR::rows::ui_menu_key, &OnKeyRowChanged);
    coop::config::Subscribe(CR::rows::chat_key, &OnKeyRowChanged);
    coop::config::Subscribe(CR::rows::ui_screenshot_key, &OnKeyRowChanged);
    OnKeyRowChanged();
}

unsigned MenuVk() { return g_menuVk.load(std::memory_order_acquire); }
unsigned ChatVk() { return g_chatVk.load(std::memory_order_acquire); }
unsigned ScreenshotVk() { return g_screenshotVk.load(std::memory_order_acquire); }

Function FunctionOnKey(uint16_t vk, uint8_t mods) {
    if (vk == 0) return Function::None;
    if (vk == VK_F4 && (mods & coop::input::game_key_use::kAlt) != 0) return Function::CloseWindow;
    // Asked of the rows, not of the codes above, which follow a set one task later: the Binds screen judges a key right
    // after it has written another row.
    if (vk == MenuCode()) return Function::Menu;
    if (vk == ChatCode()) return Function::Chat;
    if (vk == coop::voice_chat::PttKey()) return Function::PushToTalk;
    if (vk == coop::voice_chat::RadioKey()) return Function::Radio;
    if (vk == coop::voice_chat::WhisperKey()) return Function::Whisper;
    if (vk == coop::voice_chat::MuteKey()) return Function::MicMute;
    if (vk == coop::ping::KeyVk()) return Function::Ping;
    if (vk == ScreenshotCode()) return Function::Screenshot;
    return Function::None;
}

std::string MenuKeyName() { return KeyShortName(static_cast<uint16_t>(MenuVk())); }

const char* Name(Function f) {
    switch (f) {
        case Function::Menu: return "tools";
        case Function::Chat: return "chat";
        case Function::PushToTalk: return "push-to-talk";
        case Function::Radio: return "radio";
        case Function::Whisper: return "whisper";
        case Function::MicMute: return "microphone mute";
        case Function::CloseWindow: return "closing the window";
        case Function::Ping: return "ping";
        case Function::Screenshot: return "screenshot";
        default: return "";
    }
}

std::string KeyShortName(uint16_t vk) {
    if (vk >= 'A' && vk <= 'Z') return std::string(1, static_cast<char>(vk));
    if (vk >= '0' && vk <= '9') return std::string(1, static_cast<char>(vk));
    if (vk >= VK_F1 && vk <= VK_F24) {
        char b[8];
        std::snprintf(b, sizeof(b), "F%u", static_cast<unsigned>(vk - VK_F1 + 1));
        return b;
    }
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) {
        char b[12];
        std::snprintf(b, sizeof(b), "Num%u", static_cast<unsigned>(vk - VK_NUMPAD0));
        return b;
    }
    switch (vk) {
        case VK_BACK:       return "Back";
        case VK_TAB:        return "Tab";
        case VK_RETURN:     return "Enter";
        case VK_SPACE:      return "Space";
        case VK_PRIOR:      return "PgUp";
        case VK_NEXT:       return "PgDn";
        case VK_END:        return "End";
        case VK_HOME:       return "Home";
        case VK_LEFT:       return "Left";
        case VK_UP:         return "Up";
        case VK_RIGHT:      return "Right";
        case VK_DOWN:       return "Down";
        case VK_INSERT:     return "Ins";
        case VK_DELETE:     return "Del";
        case VK_MULTIPLY:   return "Num*";
        case VK_ADD:        return "Num+";
        case VK_SUBTRACT:   return "Num-";
        case VK_DECIMAL:    return "Num.";
        case VK_DIVIDE:     return "Num/";
        case VK_OEM_1:      return ";";
        case VK_OEM_PLUS:   return "=";
        case VK_OEM_COMMA:  return ",";
        case VK_OEM_MINUS:  return "-";
        case VK_OEM_PERIOD: return ".";
        case VK_OEM_2:      return "/";
        case VK_OEM_3:      return "~";
        case VK_OEM_4:      return "[";
        case VK_OEM_5:      return "\\";
        case VK_OEM_6:      return "]";
        case VK_OEM_7:      return "'";
        case VK_PAUSE:      return "Pause";
        case VK_SNAPSHOT:   return "PrtSc";
        default: {
            char b[16];
            std::snprintf(b, sizeof(b), "VK_%02X", static_cast<unsigned>(vk));
            return b;
        }
    }
}

}  // namespace ui::mod_keys
