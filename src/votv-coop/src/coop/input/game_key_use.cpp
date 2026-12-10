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

// The engine's names for the keyboard keys (EKeys), against the virtual-key code a press of each arrives as. The names
// are compared without case, as the game's own saved table does not keep one (a name is re-cased on save).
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
    {"LeftAlt", VK_MENU}, {"RightAlt", VK_MENU},
    {"Semicolon", VK_OEM_1}, {"Equals", VK_OEM_PLUS}, {"Comma", VK_OEM_COMMA}, {"Hyphen", VK_OEM_MINUS},
    {"Underscore", VK_OEM_MINUS}, {"Period", VK_OEM_PERIOD}, {"Slash", VK_OEM_2}, {"Tilde", VK_OEM_3},
    {"LeftBracket", VK_OEM_4}, {"Backslash", VK_OEM_5}, {"RightBracket", VK_OEM_6}, {"Apostrophe", VK_OEM_7},
    {"Quote", VK_OEM_7},
};

// What the table's modifier keys arrive as in a press: the left and right keys both set the one generic modifier state.
struct Modifier {
    uint8_t bit;
    const char* label;
    uint16_t vk;
};
constexpr Modifier kModifiers[] = {{kCtrl, "Ctrl", VK_CONTROL}, {kShift, "Shift", VK_SHIFT}, {kAlt, "Alt", VK_MENU}};

// Keys that are not on the keyboard. Their rows can never be a keyboard press, so they are known and skipped.
bool NonKeyboard(const std::string& lower) {
    static const char* const kPrefixes[] = {"none", "mouse", "leftmouse", "rightmouse", "middlemouse", "thumbmouse", "gamepad",
                                            "steam", "vive", "oculus", "mixedreality", "motioncontroller", "tilt", "gesture",
                                            "touch", "invalid"};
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

// The virtual-key a row's key is: 0 when it is not a keyboard key, -1 when the table does not know its name (said once). A
// name the table does not know could be any key, so it makes the whole table unreadable rather than free.
int VkOf(const std::string& keyName) {
    const std::string lower = Lower(keyName);
    const auto& table = KeyboardByName();
    const auto it = table.find(lower);
    if (it != table.end()) return it->second;
    if (NonKeyboard(lower)) return 0;
    static std::set<std::string> said;
    if (said.insert(lower).second)
        UE_LOGW("game_key_use: the game binds a key named '%s' that this table does not know; the game's keys are treated "
                "as unreadable", keyName.c_str());
    return -1;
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
        const int vk = VkOf(u.key);
        if (vk < 0) {   // a key this build does not know: it could be any key, so the table is not trusted
            t.rows.clear();
            return t;
        }
        if (vk != 0) t.rows.push_back({static_cast<uint16_t>(vk), RowMods(u), u.action});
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
