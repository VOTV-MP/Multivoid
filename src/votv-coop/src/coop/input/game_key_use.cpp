// coop/input/game_key_use.cpp -- see coop/input/game_key_use.h.

#include "coop/input/game_key_use.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/input_settings.h"

#include <windows.h>

#include <cctype>
#include <set>
#include <unordered_map>
#include <vector>

namespace coop::input::game_key_use {
namespace {

namespace IS = ue_wrap::input_settings;

std::string Lower(const std::string& s) {
    std::string o = s;
    for (char& c : o) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return o;
}

// The engine's names for the keys of a keyboard (EKeys), against the virtual-key code a press of each arrives as. The names
// come from the game itself: the engine's key-name literals sit as one run of strings in the game's executable (checked in
// VotV-Win64-Shipping.exe, game 0.9.0n: Zero..Nine, the letters, NumPadZero..NumPadNine, Decimal, F1..F12, NumLock,
// ScrollLock, the Left/Right Shift, Control, Alt and Command keys, Semicolon, Equals, Comma, Hyphen, Period, Slash, Tilde,
// LeftBracket, Backslash, RightBracket, Apostrophe, then the character keys below, then the Gamepad_* block); the engine has
// no F13..F24 key. They are compared without case, as the game's own saved table does not keep one (a name is re-cased on
// save). The VK of each is the Windows one a press of it arrives as.
struct NamedKey {
    const char* name;
    uint16_t vk;
};
constexpr NamedKey kKeyboard[] = {
    {"BackSpace", VK_BACK}, {"Tab", VK_TAB}, {"Enter", VK_RETURN}, {"Pause", VK_PAUSE}, {"CapsLock", VK_CAPITAL},
    {"Escape", VK_ESCAPE}, {"SpaceBar", VK_SPACE}, {"PageUp", VK_PRIOR}, {"PageDown", VK_NEXT}, {"End", VK_END},
    {"Home", VK_HOME}, {"Left", VK_LEFT}, {"Up", VK_UP}, {"Right", VK_RIGHT}, {"Down", VK_DOWN},
    {"Insert", VK_INSERT}, {"Delete", VK_DELETE},
    {"Zero", '0'}, {"One", '1'}, {"Two", '2'}, {"Three", '3'}, {"Four", '4'},
    {"Five", '5'}, {"Six", '6'}, {"Seven", '7'}, {"Eight", '8'}, {"Nine", '9'},
    {"A", 'A'}, {"B", 'B'}, {"C", 'C'}, {"D", 'D'}, {"E", 'E'}, {"F", 'F'}, {"G", 'G'}, {"H", 'H'}, {"I", 'I'},
    {"J", 'J'}, {"K", 'K'}, {"L", 'L'}, {"M", 'M'}, {"N", 'N'}, {"O", 'O'}, {"P", 'P'}, {"Q", 'Q'}, {"R", 'R'},
    {"S", 'S'}, {"T", 'T'}, {"U", 'U'}, {"V", 'V'}, {"W", 'W'}, {"X", 'X'}, {"Y", 'Y'}, {"Z", 'Z'},
    {"NumPadZero", VK_NUMPAD0}, {"NumPadOne", VK_NUMPAD1}, {"NumPadTwo", VK_NUMPAD2}, {"NumPadThree", VK_NUMPAD3},
    {"NumPadFour", VK_NUMPAD4}, {"NumPadFive", VK_NUMPAD5}, {"NumPadSix", VK_NUMPAD6}, {"NumPadSeven", VK_NUMPAD7},
    {"NumPadEight", VK_NUMPAD8}, {"NumPadNine", VK_NUMPAD9},
    {"Multiply", VK_MULTIPLY}, {"Add", VK_ADD}, {"Subtract", VK_SUBTRACT}, {"Decimal", VK_DECIMAL},
    {"Divide", VK_DIVIDE},
    {"F1", VK_F1}, {"F2", VK_F2}, {"F3", VK_F3}, {"F4", VK_F4}, {"F5", VK_F5}, {"F6", VK_F6}, {"F7", VK_F7},
    {"F8", VK_F8}, {"F9", VK_F9}, {"F10", VK_F10}, {"F11", VK_F11}, {"F12", VK_F12},
    {"NumLock", VK_NUMLOCK}, {"ScrollLock", VK_SCROLL},
    {"LeftShift", VK_SHIFT}, {"RightShift", VK_SHIFT},
    {"LeftControl", VK_CONTROL}, {"RightControl", VK_CONTROL},
    {"LeftAlt", VK_MENU}, {"RightAlt", VK_MENU}, {"LeftCommand", VK_LWIN}, {"RightCommand", VK_RWIN},
    {"Semicolon", VK_OEM_1}, {"Equals", VK_OEM_PLUS}, {"Comma", VK_OEM_COMMA}, {"Hyphen", VK_OEM_MINUS},
    {"Period", VK_OEM_PERIOD}, {"Slash", VK_OEM_2}, {"Tilde", VK_OEM_3},
    {"LeftBracket", VK_OEM_4}, {"Backslash", VK_OEM_5}, {"RightBracket", VK_OEM_6}, {"Apostrophe", VK_OEM_7},
};

// What the table's modifier keys arrive as in a press: the left and right keys both set the one generic modifier state.
struct Modifier {
    uint8_t bit;
    const char* label;
    uint16_t vk;
};
constexpr Modifier kModifiers[] = {{kCtrl, "Ctrl", VK_CONTROL}, {kShift, "Shift", VK_SHIFT}, {kAlt, "Alt", VK_MENU}};

// The engine's character keys (the same run of names in the game's executable, after Apostrophe): each is a character a
// layout produces, not a position, so the key that makes it is asked of the layout in use (VkKeyScanW), with the shift
// state that makes it: on a US layout Asterix is Shift+8, on others a key of its own. The engine's own spellings
// (Asterix, LeftParantheses) are kept. A character the layout cannot type is on no key of this keyboard.
struct CharKey {
    const char* name;
    wchar_t ch;
};
constexpr CharKey kCharKeys[] = {
    {"Ampersand", L'&'}, {"Asterix", L'*'}, {"Caret", L'^'}, {"Colon", L':'}, {"Dollar", L'$'},
    {"Exclamation", L'!'}, {"LeftParantheses", L'('}, {"RightParantheses", L')'}, {"Quote", L'"'},
    {"Underscore", L'_'}, {"A_AccentGrave", L'à'}, {"C_Cedille", L'ç'}, {"E_AccentGrave", L'è'},
    {"E_AccentAigu", L'é'}, {"Section", L'§'},
};

// Keys that cannot be a press of a keyboard: the mouse, the gamepad, touch, motion and the headsets' controllers. Their
// rows can never collide with a virtual-key code, so they are known and skipped.
bool NonKeyboard(const std::string& lower) {
    static const char* const kPrefixes[] = {"none", "mouse", "leftmouse", "rightmouse", "middlemouse", "thumbmouse",
                                            "gamepad", "steam", "vive", "valveindex", "oculus", "mixedreality",
                                            "motioncontroller", "tilt", "rotationrate", "gravity", "acceleration", "gesture",
                                            "touch", "android", "invalid"};
    for (const char* p : kPrefixes)
        if (lower.rfind(p, 0) == 0) return true;
    return false;
}

const std::unordered_map<std::string, uint16_t>& KeyboardByName() {
    static const std::unordered_map<std::string, uint16_t> table = [] {
        std::unordered_map<std::string, uint16_t> m;
        for (const NamedKey& k : kKeyboard) m.emplace(Lower(k.name), k.vk);
        return m;
    }();
    return table;
}

// What a row's key is as a press: `vk` the virtual-key code (0 when no press of this keyboard is that key), `need` the
// modifiers that press carries beyond the row's own (a character key made with Shift).
struct Resolved {
    uint16_t vk = 0;
    uint8_t need = 0;
};

// A row's key as a press. A name that is not a keyboard key is skipped; so is one this table does not know (said once),
// since a name no keyboard names cannot be matched by a press; the table stays readable.
Resolved ResolveKey(const std::string& keyName) {
    const std::string lower = Lower(keyName);
    const auto& table = KeyboardByName();
    const auto it = table.find(lower);
    if (it != table.end()) return {it->second, 0};
    for (const CharKey& c : kCharKeys) {
        if (Lower(c.name) != lower) continue;
        const SHORT scan = ::VkKeyScanW(c.ch);
        if (scan == -1) return {};
        const uint8_t state = static_cast<uint8_t>((scan >> 8) & 0xFF);   // 1 Shift, 2 Ctrl, 4 Alt
        return {static_cast<uint16_t>(scan & 0xFF), static_cast<uint8_t>(((state & 1) ? kShift : 0) |
                                                                          ((state & 2) ? kCtrl : 0) |
                                                                          ((state & 4) ? kAlt : 0))};
    }
    if (NonKeyboard(lower)) return {};
    static std::set<std::string> said;
    if (said.insert(lower).second)
        UE_LOGW("game_key_use: the game binds a key named '%s' that is not in the engine's key names this table lists; "
                "it is skipped as not a keyboard key", keyName.c_str());
    return {};
}

// The game's action names on one key, each once, in table order.
class NameList {
public:
    void Add(const std::string& name) {
        for (const std::string& n : names_)
            if (n == name) return;
        names_.push_back(name);
    }
    bool Empty() const { return names_.empty(); }
    // The first kShown names comma-joined, "..." after them when there are more.
    std::string Joined() const {
        constexpr size_t kShown = 6;
        std::string out;
        for (size_t i = 0; i < names_.size() && i < kShown; ++i) {
            if (i) out += ", ";
            out += names_[i];
        }
        if (names_.size() > kShown) out += ", ...";
        return out;
    }

private:
    std::vector<std::string> names_;
};

// The row's modifiers as the encoding of the header.
uint8_t RowMods(const IS::KeyUse& u) {
    return static_cast<uint8_t>((u.ctrl ? kCtrl : 0) | (u.shift ? kShift : 0) | (u.alt ? kAlt : 0));
}

}  // namespace

Table ReadTable() {
    Table t;
    std::vector<IS::KeyUse> rows;
    if (!IS::ReadMappings(rows)) return t;
    t.rows.reserve(rows.size());
    for (const IS::KeyUse& u : rows) {
        const Resolved key = ResolveKey(u.key);
        if (key.vk != 0) t.rows.push_back({key.vk, static_cast<uint8_t>(RowMods(u) | key.need), u.action});
    }
    t.readable = true;
    return t;
}

Verdict Check(const Table& table, uint16_t vk, uint8_t mods) {
    Verdict v;
    if (!table.readable) {
        v.kind = Kind::Unreadable;
        return v;
    }
    const std::vector<Row>& rows = table.rows;

    // A row on the key whose modifiers this press holds takes the press when the press holds nothing more, or when a
    // modifier it holds beyond the row's is itself a key the game binds (held for the game's own use, then this press).
    NameList hard, soft;
    const Modifier* softMod = nullptr;
    NameList softModActions;
    for (const Row& row : rows) {
        if (row.vk != vk) continue;
        if ((row.need & ~mods) != 0) continue;   // the row asks for a modifier this press does not hold
        const uint8_t extra = static_cast<uint8_t>(mods & ~row.need);
        if (extra == 0) {
            hard.Add(row.action);
            continue;
        }
        for (const Modifier& m : kModifiers) {
            if ((extra & m.bit) == 0) continue;
            NameList onModifier;
            for (const Row& other : rows)
                if (other.vk == m.vk) onModifier.Add(other.action);
            if (onModifier.Empty()) continue;
            if (!softMod) {
                softMod = &m;
                softModActions = onModifier;
            }
            soft.Add(row.action);
        }
    }
    if (!hard.Empty()) {
        v.kind = Kind::KeyUsed;
        v.actions = hard.Joined();
    } else if (!soft.Empty()) {
        v.kind = Kind::ModifierUsed;
        v.actions = soft.Joined();
        v.modifier = softMod->label;
        v.modActions = softModActions.Joined();
    }
    return v;
}

}  // namespace coop::input::game_key_use
