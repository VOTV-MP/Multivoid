// ui/mod_keys.cpp -- see ui/mod_keys.h.

#include "ui/mod_keys.h"

#include "coop/cheats/world_cheats.h"
#include "coop/comms/ping.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/input/game_key_use.h"
#include "coop/input/key_token.h"
#include "coop/voice/voice_chat.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/world_identity.h"

#include <windows.h>

#include <atomic>
#include <cstdio>

namespace ui::mod_keys {
namespace {

namespace CR = coop::config_registry;

std::atomic<unsigned> g_menuVk{0};
std::atomic<unsigned> g_cheatMenuVk{0};
std::atomic<unsigned> g_cameraVk{0};
std::atomic<unsigned> g_chatVk{0};
std::atomic<unsigned> g_screenshotVk{0};
bool (*g_switchShownOn)() = nullptr;            // boot; read on the game thread
bool (*g_savedBindOnKey)(uint16_t) = nullptr;   // the same

// The code a key row holds. `emptyIsDefault`: the function cannot be left without a key, so a value that names none,
// empty or not, is the row's default.
unsigned CodeOf(const CR::StringRow& row, bool emptyIsDefault) {
    const int code = coop::input::key_token::KeyOfToken(coop::config::ResolveString(row));
    if (code == 0 && emptyIsDefault) return static_cast<unsigned>(coop::input::key_token::KeyOfToken(row.row->defS));
    return static_cast<unsigned>(code);
}
unsigned MenuCode() { return CodeOf(CR::rows::ui_menu_key, true); }
unsigned CheatMenuCode() { return CodeOf(CR::rows::cheats_menu_key, true); }
unsigned CameraCode() { return CodeOf(CR::rows::cheats_camera_key, false); }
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

// Whether two of the mod's functions ever wait for a key at the same time. All do but one pair: the server list listens
// in the main menu and the cheat menu in a world, so those two may stand on one key.
bool ListenTogether(Function a, Function b) {
    return !((a == Function::Menu && b == Function::CheatMenu) || (a == Function::CheatMenu && b == Function::Menu));
}

void OnKeyRowChanged() {
    static std::string saidMenu, saidCheatMenu, saidChat;
    SayUnreadable(CR::rows::ui_menu_key, saidMenu);
    SayUnreadable(CR::rows::cheats_menu_key, saidCheatMenu);
    SayUnreadable(CR::rows::chat_key, saidChat);
    g_menuVk.store(MenuCode(), std::memory_order_release);
    g_cheatMenuVk.store(CheatMenuCode(), std::memory_order_release);
    g_cameraVk.store(CameraCode(), std::memory_order_release);
    g_chatVk.store(ChatCode(), std::memory_order_release);
    g_screenshotVk.store(ScreenshotCode(), std::memory_order_release);
}

// The name of `f`'s key while a press of it does `f`, else "". A saved bind takes the press of a key that gives way.
std::string NameIfItDoes(Function f, unsigned vk) {
    if (vk == 0) return {};
    const auto key = static_cast<uint16_t>(vk);
    if (FunctionOnKey(key, 0, f) != f || (g_savedBindOnKey && g_savedBindOnKey(key))) return {};
    return KeyShortName(key);
}

}  // namespace

void SubscribeRows() {
    coop::config::Subscribe(CR::rows::ui_menu_key, &OnKeyRowChanged);
    coop::config::Subscribe(CR::rows::cheats_menu_key, &OnKeyRowChanged);
    coop::config::Subscribe(CR::rows::cheats_camera_key, &OnKeyRowChanged);
    coop::config::Subscribe(CR::rows::chat_key, &OnKeyRowChanged);
    coop::config::Subscribe(CR::rows::ui_screenshot_key, &OnKeyRowChanged);
    OnKeyRowChanged();
}

unsigned MenuVk() { return g_menuVk.load(std::memory_order_acquire); }
unsigned CheatMenuVk() { return g_cheatMenuVk.load(std::memory_order_acquire); }
unsigned CameraVk() { return g_cameraVk.load(std::memory_order_acquire); }
unsigned ChatVk() { return g_chatVk.load(std::memory_order_acquire); }
unsigned ScreenshotVk() { return g_screenshotVk.load(std::memory_order_acquire); }

Function FunctionOnKey(uint16_t vk, uint8_t mods, Function asker) {
    if (vk == 0) return Function::None;
    if (vk == VK_F4 && (mods & coop::input::game_key_use::kAlt) != 0) return Function::CloseWindow;
    // Asked of the rows, not of the codes above, which follow a set one task later: the Binds screen judges a key right
    // after it has written another row.
    const auto holds = [vk, asker](Function f, unsigned code) { return vk == code && ListenTogether(asker, f); };
    if (holds(Function::Menu, MenuCode())) return Function::Menu;
    if (holds(Function::Chat, ChatCode())) return Function::Chat;
    if (holds(Function::PushToTalk, coop::voice_chat::PttKey())) return Function::PushToTalk;
    if (holds(Function::Radio, coop::voice_chat::RadioKey())) return Function::Radio;
    if (holds(Function::Whisper, coop::voice_chat::WhisperKey())) return Function::Whisper;
    if (holds(Function::MicMute, coop::voice_chat::MuteKey())) return Function::MicMute;
    if (holds(Function::Ping, coop::ping::KeyVk())) return Function::Ping;
    if (holds(Function::Screenshot, ScreenshotCode())) return Function::Screenshot;
    if (holds(Function::CheatMenu, CheatMenuCode()) && CheatKeysShown()) return Function::CheatMenu;
    if (holds(Function::Freecam, CameraCode()) && CheatKeysShown()) return Function::Freecam;
    return Function::None;
}

bool GivesWayToBind(Function f) {
    return f == Function::Ping || f == Function::Screenshot || f == Function::CheatMenu || f == Function::Freecam;
}

bool CheatKeysShown() {
    if (ue_wrap::world_identity::CurrentWorldKind() == ue_wrap::world_identity::WorldKind::Gameplay)
        return coop::cheats::world_cheats::On();
    return g_switchShownOn && g_switchShownOn();
}

void SetSwitchProbe(bool (*shownOn)()) { g_switchShownOn = shownOn; }

void SetBindProbe(bool (*savedOnKey)(uint16_t vk)) { g_savedBindOnKey = savedOnKey; }

std::string CheatMenuKeyName() { return NameIfItDoes(Function::CheatMenu, CheatMenuVk()); }
std::string CameraKeyName() { return NameIfItDoes(Function::Freecam, CameraVk()); }

const char* Name(Function f) {
    switch (f) {
        case Function::Menu: return "server list";
        case Function::CheatMenu: return "cheat menu";
        case Function::Freecam: return "free camera";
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
