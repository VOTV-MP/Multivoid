// ui/mod_settings/mod_settings_binds_keys.cpp -- the one table between the engine's key names (what the game's Binds screen holds
// and shows) and the Windows key codes the mod's voice rows hold. See mod_settings_binds_detail.h.
//
// A voice row spells its key as coop/voice/voice_chat reads it: a single letter or digit as itself, anything else as a virtual-key
// number. The table holds the keys a keyboard or a mouse sends; a key it does not hold (a wheel step, a gamepad button) is not a
// voice key.

#include "mod_settings_binds_detail.h"

#include "coop/voice/voice_chat.h"

#include <cstdio>
#include <cstring>

namespace ui::mod_settings::detail::binds {
namespace {

struct KeyName {
    const char* name;
    int         vk;
};

#define MS_LETTER(c) {#c, #c[0]}
const KeyName kKeys[] = {
    {"LeftMouseButton", 0x01}, {"RightMouseButton", 0x02}, {"MiddleMouseButton", 0x04}, {"ThumbMouseButton", 0x05},
    {"ThumbMouseButton2", 0x06},
    {"BackSpace", 0x08}, {"Tab", 0x09}, {"Enter", 0x0D}, {"Pause", 0x13}, {"CapsLock", 0x14}, {"Escape", 0x1B},
    {"SpaceBar", 0x20}, {"PageUp", 0x21}, {"PageDown", 0x22}, {"End", 0x23}, {"Home", 0x24},
    {"Left", 0x25}, {"Up", 0x26}, {"Right", 0x27}, {"Down", 0x28}, {"Insert", 0x2D}, {"Delete", 0x2E},
    {"Zero", '0'}, {"One", '1'}, {"Two", '2'}, {"Three", '3'}, {"Four", '4'},
    {"Five", '5'}, {"Six", '6'}, {"Seven", '7'}, {"Eight", '8'}, {"Nine", '9'},
    MS_LETTER(A), MS_LETTER(B), MS_LETTER(C), MS_LETTER(D), MS_LETTER(E), MS_LETTER(F), MS_LETTER(G),
    MS_LETTER(H), MS_LETTER(I), MS_LETTER(J), MS_LETTER(K), MS_LETTER(L), MS_LETTER(M), MS_LETTER(N),
    MS_LETTER(O), MS_LETTER(P), MS_LETTER(Q), MS_LETTER(R), MS_LETTER(S), MS_LETTER(T), MS_LETTER(U),
    MS_LETTER(V), MS_LETTER(W), MS_LETTER(X), MS_LETTER(Y), MS_LETTER(Z),
    {"NumPadZero", 0x60}, {"NumPadOne", 0x61}, {"NumPadTwo", 0x62}, {"NumPadThree", 0x63}, {"NumPadFour", 0x64},
    {"NumPadFive", 0x65}, {"NumPadSix", 0x66}, {"NumPadSeven", 0x67}, {"NumPadEight", 0x68}, {"NumPadNine", 0x69},
    {"Multiply", 0x6A}, {"Add", 0x6B}, {"Subtract", 0x6D}, {"Decimal", 0x6E}, {"Divide", 0x6F},
    {"F1", 0x70}, {"F2", 0x71}, {"F3", 0x72}, {"F4", 0x73}, {"F5", 0x74}, {"F6", 0x75},
    {"F7", 0x76}, {"F8", 0x77}, {"F9", 0x78}, {"F10", 0x79}, {"F11", 0x7A}, {"F12", 0x7B},
    {"NumLock", 0x90}, {"ScrollLock", 0x91},
    {"LeftShift", 0xA0}, {"RightShift", 0xA1}, {"LeftControl", 0xA2}, {"RightControl", 0xA3},
    {"LeftAlt", 0xA4}, {"RightAlt", 0xA5},
    {"Semicolon", 0xBA}, {"Equals", 0xBB}, {"Comma", 0xBC}, {"Hyphen", 0xBD}, {"Period", 0xBE}, {"Slash", 0xBF},
    {"Tilde", 0xC0}, {"LeftBracket", 0xDB}, {"Backslash", 0xDC}, {"RightBracket", 0xDD}, {"Apostrophe", 0xDE},
};
#undef MS_LETTER

constexpr const char* kNone = "None";   // the engine's name for no key: a row that holds no key

bool IsLetterOrDigit(int vk) { return (vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9'); }

}  // namespace

int VkOfKeyName(const std::string& keyName) {
    for (const KeyName& k : kKeys)
        if (keyName == k.name) return k.vk;
    return 0;
}

const char* KeyNameOfVk(int vk) {
    for (const KeyName& k : kKeys)
        if (k.vk == vk) return k.name;
    return nullptr;
}

std::string TokenOfVk(int vk) {
    if (IsLetterOrDigit(vk)) return std::string(1, static_cast<char>(vk));
    char hex[16];
    std::snprintf(hex, sizeof(hex), "0x%02X", vk);
    return hex;
}

const char* KeyNameOfToken(const std::string& token) {
    if (token.empty()) return kNone;
    return KeyNameOfVk(coop::voice_chat::KeyOfToken(token));
}

size_t KeyTableSize() { return sizeof(kKeys) / sizeof(kKeys[0]); }

}  // namespace ui::mod_settings::detail::binds
