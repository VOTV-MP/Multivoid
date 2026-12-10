// ui/cheat_events_pane.cpp -- F1 > Host tools > Events (and, when the host allows it, Player tools > Events).
//
// The game's events, grouped by kind, each a button that triggers it: the table coop/dev/event_trigger keeps from the
// game's own event list. A trigger is coop::cheats::FireEvent -- run at once by the host (its watch broadcasts the fire
// and every client replays it), asked of the host by a client. A player is offered only the events that do not move
// players or advance the story. On the host, an event that arms a level volume also gets a NOW! button that completes
// it, and a dangerous event asks for Ctrl+click.
//
// Each event can also be bound to a key (saved in multivoid.ini as ui.event_binds). The window procedure only records a
// press: it captures a key for a Bind click and recognises a press of a bound key, and everything that touches the
// game -- judging a new bind against the game's own keys, and firing the event -- runs on the game thread, posted
// through ue_wrap/core/game_thread Post. A key the game binds itself is refused (coop/input/game_key_use), so a bound
// key never takes the player's own control away.

#include "ui/cheat_panes.h"

#include "coop/cheats/cheat_request.h"
#include "coop/cheats/cheat_run.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/dev_gate.h"
#include "coop/dev/event_force.h"
#include "coop/dev/event_trigger.h"
#include "coop/input/game_key_use.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ui/overlay_hotkeys.h"
#include "ui/scale.h"

#include "imgui.h"

#include <windows.h>

#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace ui::cheat_panes {
namespace {

using ui::scale::S;
namespace ET = coop::dev::event_trigger;
namespace EF = coop::dev::event_force;
namespace CH = coop::cheats;
namespace GK = coop::input::game_key_use;
namespace GT = ue_wrap::game_thread;

constexpr uint8_t kModCtrl = GK::kCtrl;
constexpr uint8_t kModShift = GK::kShift;
constexpr uint8_t kModAlt = GK::kAlt;

// ui.event_binds is read from a file a person can edit: its whole length and each item's are bounded, and nothing past
// them is looked at.
constexpr size_t kBindsMaxChars = 8192;
constexpr size_t kBindItemMaxChars = 96;

struct KeyBind {
    uint16_t vk = 0;
    uint8_t mods = 0;
    bool operator==(const KeyBind& o) const { return vk == o.vk && mods == o.mods; }
};

// Why the last key was not bound, kept as data for the pane to word (the pane's language is the render thread's).
struct Refusal {
    GK::Kind kind = GK::Kind::Free;   // the game's key refused; Free: not that
    ui::overlay_hotkeys::Function ours = ui::overlay_hotkeys::Function::None;   // a Multivoid key refused; None: not that
    bool Active() const { return kind != GK::Kind::Free || ours != ui::overlay_hotkeys::Function::None; }
    bool wasSaved = false;            // a saved bind removed at load, not a key just pressed
    std::string eventName;
    std::string keyText;
    std::string baseKeyText;
    GK::Verdict why;
};

std::mutex g_bindMutex;
std::unordered_map<std::string, KeyBind> g_binds;  // guarded by g_bindMutex
std::string g_captureEvent;                        // guarded by g_bindMutex
Refusal g_refusal;                                 // guarded by g_bindMutex
std::atomic<bool> g_capturing{false};
std::atomic<bool> g_hasBinds{false};
// The saved binds were judged against the game's keys and none is taken until they were: a bind the game's table
// refuses must not fire in the meantime.
std::atomic<bool> g_validated{false};
std::once_flag g_bindsLoadedOnce;

std::atomic<uint32_t> g_nAccepted{0};
std::atomic<uint32_t> g_nRefused{0};
std::atomic<uint32_t> g_nFired{0};
std::atomic<uint32_t> g_nFiredOffGameThread{0};
std::atomic<uint32_t> g_nSaveRefused{0};

// Developer red arms (dev rows, BOTH peers), read once: the cheat drill must FAIL under each.
bool ConflictCheckOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::event_bind_conflict_check_off);
    return off;
}
bool FireInPlace() {
    static const bool inPlace = coop::config::ResolveFlag(coop::config_registry::rows::event_bind_direct_fire);
    return inPlace;
}

const ET::EventInfo* FindEventByName(const std::string& name) {
    for (const auto& ev : ET::Events()) {
        if (name == ev.name) return &ev;
    }
    return nullptr;
}

uint8_t ReadCurrentMods() {
    uint8_t m = 0;
    if ((::GetKeyState(VK_CONTROL) & 0x8000) != 0) m |= kModCtrl;
    if ((::GetKeyState(VK_SHIFT)   & 0x8000) != 0) m |= kModShift;
    if ((::GetKeyState(VK_MENU)    & 0x8000) != 0) m |= kModAlt;
    return m;
}

bool IsBareModifierVk(uint16_t vk) {
    switch (vk) {
        case VK_SHIFT: case VK_CONTROL: case VK_MENU:
        case VK_LSHIFT: case VK_RSHIFT:
        case VK_LCONTROL: case VK_RCONTROL:
        case VK_LMENU: case VK_RMENU:
        case VK_LWIN: case VK_RWIN:
        case VK_CAPITAL: case VK_NUMLOCK: case VK_SCROLL:
            return true;
        default:
            return false;
    }
}

std::string VkShortName(uint16_t vk) {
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

std::string FormatBind(const KeyBind& b) {
    if (b.vk == 0) return {};
    std::string out;
    if (b.mods & kModCtrl)  out += "Ctrl+";
    if (b.mods & kModShift) out += "Shift+";
    if (b.mods & kModAlt)   out += "Alt+";
    out += VkShortName(b.vk);
    return out;
}

std::string SerializeBindsLocked() {
    std::string out;
    for (const auto& [name, b] : g_binds) {
        if (b.vk == 0) continue;
        // The item grammar's own separators cannot be inside a name; the table's names never hold them.
        if (name.find_first_of(",=") != std::string::npos) continue;
        if (!out.empty()) out.push_back(',');
        char buf[32];
        if (b.mods != 0)
            std::snprintf(buf, sizeof(buf), "%u:%u", static_cast<unsigned>(b.mods), static_cast<unsigned>(b.vk));
        else
            std::snprintf(buf, sizeof(buf), "%u", static_cast<unsigned>(b.vk));
        out += name;
        out.push_back('=');
        out += buf;
    }
    return out;
}

void SaveSerializedBinds(const std::string& s) {
    if (s.size() > kBindsMaxChars) {
        ++g_nSaveRefused;
        UE_LOGW("event_binds: %zu characters of binds is past the %zu a ui.event_binds value may hold; not saved",
                s.size(), kBindsMaxChars);
        return;
    }
    const coop::config::SetResult r = coop::config::SetValue(coop::config_registry::rows::ui_event_binds, s.c_str());
    if (r == coop::config::SetResult::Refused) {
        ++g_nSaveRefused;
        UE_LOGW("event_binds: the config refused the ui.event_binds value; the binds hold for this run only");
    } else if (r == coop::config::SetResult::HeldNotSaved) {
        UE_LOGW("event_binds: multivoid.ini could not be written; the binds hold for this run only");
    }
}

// All of `s` as a decimal number of at most `maxDigits` digits.
bool ParseDigits(const std::string& s, size_t maxDigits, unsigned& out) {
    if (s.empty() || s.size() > maxDigits) return false;
    unsigned v = 0;
    for (const char c : s) {
        if (c < '0' || c > '9') return false;
        v = v * 10u + static_cast<unsigned>(c - '0');
    }
    out = v;
    return true;
}

// One saved item, "name=vk" or "name=mods:vk" (mods 1..7, vk 1..254). False for anything this build cannot hold: a name
// that is not an event, a number out of range, F1 (the menu's own key) or a bare modifier.
bool ParseBindItem(const std::string& item, std::string& name, KeyBind& b) {
    const size_t eq = item.find('=');
    if (eq == std::string::npos || eq == 0) return false;
    name = item.substr(0, eq);
    if (!FindEventByName(name)) return false;
    const std::string val = item.substr(eq + 1);
    const size_t colon = val.find(':');
    unsigned mods = 0;
    unsigned vk = 0;
    if (colon != std::string::npos) {
        if (!ParseDigits(val.substr(0, colon), 1, mods) || mods == 0 || mods > 7) return false;
        if (!ParseDigits(val.substr(colon + 1), 3, vk)) return false;
    } else if (!ParseDigits(val, 3, vk)) {
        return false;
    }
    if (vk == 0 || vk > 0xFEu || vk == VK_F1 || IsBareModifierVk(static_cast<uint16_t>(vk))) return false;
    b.vk = static_cast<uint16_t>(vk);
    b.mods = static_cast<uint8_t>(mods);
    return true;
}

// The saved binds of a ui.event_binds value. A value past kBindsMaxChars is refused whole; an item past
// kBindItemMaxChars, a bad item, a repeated event or a key two events claim is skipped and counted in `refused`.
std::unordered_map<std::string, KeyBind> ParseBinds(const std::string& raw, unsigned& refused) {
    std::unordered_map<std::string, KeyBind> out;
    if (raw.size() > kBindsMaxChars) {
        ++refused;
        return out;
    }
    size_t pos = 0;
    while (pos < raw.size()) {
        size_t comma = raw.find(',', pos);
        if (comma == std::string::npos) comma = raw.size();
        const std::string item = raw.substr(pos, comma - pos);
        pos = comma + 1;
        if (item.empty()) continue;
        std::string name;
        KeyBind b{};
        bool taken = false;
        if (item.size() <= kBindItemMaxChars && ParseBindItem(item, name, b)) {
            taken = out.find(name) != out.end();
            for (const auto& kv : out)
                if (kv.second == b) taken = true;
        }
        if (item.size() > kBindItemMaxChars || name.empty() || b.vk == 0 || taken) {
            ++refused;
            continue;
        }
        out[name] = b;
    }
    return out;
}

// What Multivoid's own keys and the game's say of `b` for `eventName`. Multivoid's are asked first and always: those keys
// ignore modifiers, so no combination on one is free. The dev row skips the game's question (the cheat drill's red arm).
Refusal Judge(const std::string& eventName, const KeyBind& b, bool wasSaved) {
    Refusal r;
    r.eventName = eventName;
    r.wasSaved = wasSaved;
    r.keyText = FormatBind(b);
    r.baseKeyText = VkShortName(b.vk);
    r.ours = ui::overlay_hotkeys::FunctionOnKey(b.vk);
    if (r.ours != ui::overlay_hotkeys::Function::None) return r;
    if (ConflictCheckOff()) return r;
    const GK::Verdict v = GK::Check(b.vk, b.mods);
    if (v.kind == GK::Kind::Free) return r;
    r.kind = v.kind;
    r.why = v;
    return r;
}

void LogRefusal(const Refusal& r) {
    const char* const what = r.wasSaved ? "removed the saved bind of" : "did not bind";
    if (r.ours != ui::overlay_hotkeys::Function::None) {
        UE_LOGI("event_binds: %s %s on %s: it is Multivoid's key for %s", what, r.eventName.c_str(), r.keyText.c_str(),
                ui::overlay_hotkeys::Name(r.ours));
        return;
    }
    if (r.kind == GK::Kind::Unreadable) {
        UE_LOGW("event_binds: %s %s: the game's own key table could not be read", what, r.eventName.c_str());
        return;
    }
    std::string detail = r.why.actions;
    if (!r.why.modifier.empty()) detail += " (and holding " + r.why.modifier + " is the game's [" + r.why.modActions + "])";
    UE_LOGI("event_binds: %s %s on %s: the game binds [%s]", what, r.eventName.c_str(), r.keyText.c_str(), detail.c_str());
}

// The binds read from the ini, judged once on the game thread against the game's keys: one the game binds is removed
// (and said), and until this has run none fires. A table that cannot be read leaves them all off for the run, unchanged
// in the file.
void ValidateLoadedBinds() {
    std::unordered_map<std::string, KeyBind> snap;
    {
        std::lock_guard<std::mutex> lk(g_bindMutex);
        snap = g_binds;
    }
    std::vector<std::string> drop;
    Refusal first;
    for (const auto& [name, b] : snap) {
        const Refusal r = Judge(name, b, true);
        if (!r.Active()) continue;
        LogRefusal(r);
        if (r.kind == GK::Kind::Unreadable) {
            std::lock_guard<std::mutex> lk(g_bindMutex);
            g_refusal = r;
            return;
        }
        drop.push_back(name);
        if (!first.Active()) first = r;
    }
    std::string serialized;
    {
        std::lock_guard<std::mutex> lk(g_bindMutex);
        for (const std::string& n : drop) g_binds.erase(n);
        g_hasBinds.store(!g_binds.empty(), std::memory_order_release);
        if (!drop.empty()) {
            g_refusal = first;
            serialized = SerializeBindsLocked();
        }
    }
    if (!drop.empty()) SaveSerializedBinds(serialized);
    g_validated.store(true, std::memory_order_release);
}

void EnsureBindsLoaded() {
    std::call_once(g_bindsLoadedOnce, [] {
        unsigned refused = 0;
        auto parsed = ParseBinds(coop::config::ResolveString(coop::config_registry::rows::ui_event_binds), refused);
        if (refused > 0)
            UE_LOGW("event_binds: ui.event_binds held %u item(s) that are not a bind this build can take; they are ignored",
                    refused);
        const bool any = !parsed.empty();
        {
            std::lock_guard<std::mutex> lk(g_bindMutex);
            g_binds = std::move(parsed);
            g_hasBinds.store(any, std::memory_order_release);
        }
        // Nothing saved is nothing to judge; saved binds wait for the game thread's read of the game's keys.
        if (any) GT::Post([] { ValidateLoadedBinds(); });
        else g_validated.store(true, std::memory_order_release);
    });
}

// The game thread's half of a Bind click: the key was only recorded by the window procedure. A key the game binds is
// refused and the pane says which action it would have taken; any other is bound, taking the key from another event.
void CommitCapturedBind(const std::string& eventName, const KeyBind& b) {
    const Refusal r = Judge(eventName, b, false);
    if (r.Active()) {
        LogRefusal(r);
        ++g_nRefused;
        std::lock_guard<std::mutex> lk(g_bindMutex);
        g_refusal = r;
        return;
    }
    std::string serialized;
    {
        std::lock_guard<std::mutex> lk(g_bindMutex);
        for (auto it = g_binds.begin(); it != g_binds.end();) {
            if (it->first != eventName && it->second == b)
                it = g_binds.erase(it);
            else
                ++it;
        }
        g_binds[eventName] = b;
        g_refusal = Refusal{};
        g_hasBinds.store(true, std::memory_order_release);
        serialized = SerializeBindsLocked();
    }
    ++g_nAccepted;
    SaveSerializedBinds(serialized);
}

// The fire of a bound key, on the game thread: the same call the event's own button makes (a volume-gated event
// completes in one press on the host). The counters are the cheat drill's measurement.
void FireBoundEvent(const std::string& eventName) {
    ++g_nFired;
    if (!GT::IsGameThread()) ++g_nFiredOffGameThread;
    const ET::EventInfo* ev = FindEventByName(eventName);
    if (!ev) return;
    if (coop::dev_gate::Allowed() && EF::StatusFor(ev->name).hasBox)
        EF::ForceNow(ev->name);
    else
        CH::FireEvent(ev->name);
}

bool ContainsI(const char* hay, const char* needle) {
    if (!needle[0]) return true;
    for (const char* h = hay; *h; ++h) {
        const char* a = h;
        const char* b = needle;
        while (*a && *b && std::tolower(static_cast<unsigned char>(*a)) == std::tolower(static_cast<unsigned char>(*b))) {
            ++a;
            ++b;
        }
        if (!*b) return true;
    }
    return false;
}

// The native trigger time as the pane shows it: an HH:MM anchor as it is, the table's words translated.
const char* TimeText(const char* t) {
    if (std::strcmp(t, "trigger") == 0) return l10n::T("trigger");
    if (std::strcmp(t, "rep-gated") == 0) return l10n::T("rep-gated");
    if (std::strcmp(t, "ambient") == 0) return l10n::T("ambient");
    return t;
}

// The refusal as one line in the player's language (the render thread's: it holds no engine pointer).
std::string RefusalText(const Refusal& r) {
    char body[320];
    if (r.ours != ui::overlay_hotkeys::Function::None) {
        const char* what = "";
        switch (r.ours) {
            case ui::overlay_hotkeys::Function::Menu: what = l10n::T("opening this menu"); break;
            case ui::overlay_hotkeys::Function::PlayerList: what = l10n::T("the player list"); break;
            case ui::overlay_hotkeys::Function::Chat: what = l10n::T("chat"); break;
            case ui::overlay_hotkeys::Function::VoicePanel: what = l10n::T("the voice panel"); break;
            case ui::overlay_hotkeys::Function::PushToTalk: what = l10n::T("push-to-talk"); break;
            case ui::overlay_hotkeys::Function::Whisper: what = l10n::T("whispering"); break;
            case ui::overlay_hotkeys::Function::MicMute: what = l10n::T("muting the microphone"); break;
            default: break;
        }
        l10n::Fmt(body, sizeof(body), l10n::T("%1$s is Multivoid's own key for %2$s."), r.baseKeyText.c_str(), what);
    } else {
        switch (r.kind) {
            case GK::Kind::KeyUsed:
                l10n::Fmt(body, sizeof(body), l10n::T("%1$s is the game's key for \"%2$s\"."), r.keyText.c_str(),
                          r.why.actions.c_str());
                break;
            case GK::Kind::ModifierUsed:
                l10n::Fmt(body, sizeof(body),
                          l10n::T("%1$s would take the game's key %2$s (\"%3$s\") whenever you hold %4$s (\"%5$s\")."),
                          r.keyText.c_str(), r.baseKeyText.c_str(), r.why.actions.c_str(), r.why.modifier.c_str(),
                          r.why.modActions.c_str());
                break;
            case GK::Kind::Unreadable:
                std::snprintf(body, sizeof(body), "%s", l10n::T("The game's own key list could not be read."));
                break;
            default:
                return {};
        }
    }
    char line[640];
    if (r.wasSaved)
        l10n::Fmt(line, sizeof(line), l10n::T("Saved keybind for %1$s removed: %2$s"), r.eventName.c_str(), body);
    else
        l10n::Fmt(line, sizeof(line), l10n::T("Not bound to %1$s: %2$s Pick another key."), r.eventName.c_str(), body);
    return line;
}

}  // namespace

void BeginEventBindCapture(const char* eventName) {
    EnsureBindsLoaded();
    std::lock_guard<std::mutex> lk(g_bindMutex);
    g_captureEvent = eventName;
    g_refusal = Refusal{};
    g_capturing.store(true, std::memory_order_release);
}

void ClearEventBind(const char* eventName) {
    EnsureBindsLoaded();
    std::string serialized;
    bool changed = false;
    {
        std::lock_guard<std::mutex> lk(g_bindMutex);
        if (g_binds.erase(eventName) > 0) {
            changed = true;
            g_hasBinds.store(!g_binds.empty(), std::memory_order_release);
            serialized = SerializeBindsLocked();
        }
        if (g_capturing.load(std::memory_order_relaxed) && g_captureEvent == eventName) {
            g_captureEvent.clear();
            g_capturing.store(false, std::memory_order_release);
        }
    }
    if (changed) SaveSerializedBinds(serialized);
}

void CancelEventBindCapture() {
    if (!g_capturing.load(std::memory_order_relaxed)) return;
    std::lock_guard<std::mutex> lk(g_bindMutex);
    g_captureEvent.clear();
    g_capturing.store(false, std::memory_order_release);
}

bool RecordEventBindKey(uint16_t vk, uint8_t mods) {
    if (!g_capturing.load(std::memory_order_acquire)) return false;
    if (vk == VK_F1) {
        CancelEventBindCapture();
        return false;
    }
    if (vk == VK_ESCAPE) {
        CancelEventBindCapture();
        return true;
    }
    if (vk == 0 || IsBareModifierVk(vk)) return true;
    std::string eventName;
    {
        std::lock_guard<std::mutex> lk(g_bindMutex);
        if (!g_capturing.load(std::memory_order_relaxed) || g_captureEvent.empty()) return false;
        eventName = std::move(g_captureEvent);
        g_captureEvent.clear();
        g_capturing.store(false, std::memory_order_release);
    }
    // Only the press is recorded here: whether the game binds the key is read from its tables on the game thread.
    const KeyBind b{vk, static_cast<uint8_t>(mods & (kModCtrl | kModShift | kModAlt))};
    GT::Post([eventName = std::move(eventName), b] { CommitCapturedBind(eventName, b); });
    return true;
}

bool HandleEventBindCapture(unsigned msg, uintptr_t wParam, intptr_t lParam) {
    if (!g_capturing.load(std::memory_order_acquire)) return false;
    if (msg != WM_KEYDOWN && msg != WM_SYSKEYDOWN) return false;
    const uint16_t vk = static_cast<uint16_t>(wParam);
    if (vk != VK_F1 && (lParam & (1 << 30)) != 0) return true;   // a held key repeating
    return RecordEventBindKey(vk, ReadCurrentMods());
}

bool PressEventBindKey(uint16_t vk, uint8_t mods) {
    if (vk == 0 || vk == VK_F1 || IsBareModifierVk(vk)) return false;
    EnsureBindsLoaded();
    if (!g_hasBinds.load(std::memory_order_acquire) || !g_validated.load(std::memory_order_acquire)) return false;

    const KeyBind pressed{vk, mods};
    std::string eventName;
    {
        std::lock_guard<std::mutex> lk(g_bindMutex);
        for (const auto& [name, b] : g_binds) {
            if (b == pressed) {
                eventName = name;
                break;
            }
        }
    }
    if (eventName.empty()) return false;

    const ET::EventInfo* ev = FindEventByName(eventName);
    if (!ev) return false;
    const bool authority = coop::dev_gate::Allowed();
    if (!authority && !CH::OpenToPlayers(*ev)) return false;
    if (!CH::CanAsk()) return true;
    // Posted to the game thread: the window procedure only records the press. The dev row (red arm) fires in place.
    if (FireInPlace())
        FireBoundEvent(eventName);
    else
        GT::Post([eventName = std::move(eventName)] { FireBoundEvent(eventName); });
    return true;
}

bool TryTriggerEventBind(uint16_t vk) { return PressEventBindKey(vk, ReadCurrentMods()); }

EventBindStats ReadEventBindStats() {
    EventBindStats s;
    s.accepted = g_nAccepted.load(std::memory_order_relaxed);
    s.refused = g_nRefused.load(std::memory_order_relaxed);
    s.fired = g_nFired.load(std::memory_order_relaxed);
    s.firedOffGameThread = g_nFiredOffGameThread.load(std::memory_order_relaxed);
    return s;
}

std::string EventBindText(const char* eventName) {
    std::lock_guard<std::mutex> lk(g_bindMutex);
    const auto it = g_binds.find(eventName);
    return it == g_binds.end() ? std::string() : FormatBind(it->second);
}

std::string EventBindRefusedActions() {
    std::lock_guard<std::mutex> lk(g_bindMutex);
    if (!g_refusal.Active()) return {};
    return g_refusal.ours != ui::overlay_hotkeys::Function::None ? ui::overlay_hotkeys::Name(g_refusal.ours) : g_refusal.why.actions;
}

void RenderEvents() {
    EnsureBindsLoaded();
    const bool authority = coop::dev_gate::Allowed();
    const bool canAsk = CH::CanAsk();   // a client's menu offers nothing the host would drop
    if (authority) EF::RequestRefresh();   // keeps the ARMED badges live while the pane is open
    ImGui::TextDisabled("%s", l10n::T("Trigger a game event. 'day N' is the day it unlocks; the blue time is when the game "
                                      "schedules it."));
    if (authority)
        ImGui::TextDisabled("%s", l10n::T("An event with a level volume only arms it: walk in, or press NOW! to complete it. "
                                          "Red events can wreck a save: Ctrl+click."));
    ImGui::TextDisabled("%s", l10n::T("Bind puts an event on a key of your keyboard."));
    ImGui::SameLine();
    ImGui::TextDisabled("(?)");
    if (ImGui::IsItemHovered()) {
        ImGui::BeginTooltip();
        ImGui::PushTextWrapPos(S(420.0f));
        ImGui::TextUnformatted(l10n::T(
            "Click Bind, then press the key (or Ctrl, Shift or Alt with a key). A key the game already uses, such as E, "
            "or one of Multivoid's own keys, such as T for chat, is refused, so a bound key never takes one of your "
            "controls away; Ctrl, Shift or Alt with a key is allowed only when the game does not use that combination. "
            "Right-click a bound key to clear it."));
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
    static char filter[32] = {};
    ImGui::SetNextItemWidth(S(180.f));
    ImGui::InputTextWithHint("##evfilter", l10n::T("Search events..."), filter, sizeof(filter));
    const std::string status = CH::StatusLine(CH::LastStatus());
    if (!status.empty()) {
        ImGui::SameLine();
        ImGui::TextDisabled("%s", status.c_str());
    }
    Refusal refusal;
    {
        std::lock_guard<std::mutex> lk(g_bindMutex);
        refusal = g_refusal;
    }
    if (refusal.Active()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.55f, 0.45f, 1.0f));
        ImGui::TextWrapped("%s", RefusalText(refusal).c_str());
        ImGui::PopStyleColor();
    }
    ImGui::Separator();
    ImGui::BeginChild("##evlist", ImVec2(0, 0), ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar);

    std::unordered_map<std::string, KeyBind> bindsSnap;
    std::string capturingSnap;
    {
        std::lock_guard<std::mutex> lk(g_bindMutex);
        bindsSnap = g_binds;
        if (g_capturing.load(std::memory_order_relaxed)) capturingSnap = g_captureEvent;
    }

    ET::Category lastCat = ET::Category::COUNT;
    bool haveCat = false;
    for (const auto& ev : ET::Events()) {
        const bool danger = ev.risk == ET::Risk::Dangerous;
        if (!authority && !CH::OpenToPlayers(ev)) continue;
        const char* catName = l10n::T(ET::CategoryName(ev.cat));
        const char* mech = l10n::T(ev.mechanism);
        if (filter[0] && !ContainsI(ev.name, filter) && !ContainsI(catName, filter) && !ContainsI(ev.time, filter) &&
            !ContainsI(mech, filter))
            continue;
        if (!haveCat || ev.cat != lastCat) {
            lastCat = ev.cat;
            haveCat = true;
            ImGui::SeparatorText(catName);
        }
        if (danger)
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.45f, 0.40f, 1.0f));
        else if (ev.risk == ET::Risk::Caution)
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.85f, 0.45f, 1.0f));
        ImGui::BeginDisabled(!canAsk);
        const bool clicked = ImGui::Button(ev.name, ImVec2(S(150.f), 0));
        ImGui::EndDisabled();
        if (ev.risk != ET::Risk::Safe) ImGui::PopStyleColor();
        const bool hoveredBtn = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);

        ImGui::SameLine();
        ImGui::PushID(ev.name);
        const bool isCap = (capturingSnap == ev.name);
        const auto bindIt = bindsSnap.find(ev.name);
        const bool hasBind = (bindIt != bindsSnap.end() && bindIt->second.vk != 0);
        const std::string keyText = hasBind ? FormatBind(bindIt->second) : std::string();

        char bindLabel[64];
        if (isCap) {
            std::snprintf(bindLabel, sizeof(bindLabel), "%s##bind", l10n::T("Press key..."));
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.65f, 0.45f, 0.12f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.75f, 0.55f, 0.18f, 1.0f));
        } else if (hasBind) {
            std::snprintf(bindLabel, sizeof(bindLabel), "%s##bind", keyText.c_str());
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.22f, 0.42f, 0.28f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.28f, 0.52f, 0.36f, 1.0f));
        } else {
            std::snprintf(bindLabel, sizeof(bindLabel), "%s##bind", l10n::T("Bind"));
        }

        if (ImGui::Button(bindLabel, ImVec2(S(78.f), 0))) {
            if (isCap) CancelEventBindCapture();
            else BeginEventBindCapture(ev.name);
        }
        if (isCap || hasBind) ImGui::PopStyleColor(2);
        if (hasBind && ImGui::IsItemClicked(ImGuiMouseButton_Right)) ClearEventBind(ev.name);
        if (ImGui::IsItemHovered()) {
            if (isCap) {
                ImGui::SetTooltip("%s", l10n::T("Press any key (or Ctrl/Shift/Alt + key). Esc to cancel."));
            } else if (hasBind) {
                char btip[128];
                l10n::Fmt(btip, sizeof(btip), l10n::T("Bound to %s. Click to rebind, right-click to clear."),
                          keyText.c_str());
                ImGui::SetTooltip("%s", btip);
            } else {
                ImGui::SetTooltip("%s", l10n::T("Click to assign a keybind to this event."));
            }
        }
        ImGui::SameLine(0.0f, S(2.0f));
        const float clearW = S(18.0f);
        if (hasBind) {
            if (ImGui::Button("x##clear", ImVec2(clearW, 0))) ClearEventBind(ev.name);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", l10n::T("Clear keybind"));
        } else {
            ImGui::Dummy(ImVec2(clearW, 0));
        }
        ImGui::PopID();

        ImGui::SameLine();
        char dayText[32];
        if (ev.dayZ >= 0) l10n::Fmt(dayText, sizeof(dayText), l10n::T("day %d"), ev.dayZ);
        else std::snprintf(dayText, sizeof(dayText), "-");
        ImGui::TextDisabled("%-7s", dayText);
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.55f, 0.85f, 0.95f, 1.0f));
        ImGui::Text("%-9s", TimeText(ev.time));
        ImGui::PopStyleColor();
        bool forceClicked = false;
        const EF::BoxStatus box = authority ? EF::StatusFor(ev.name) : EF::BoxStatus{};
        if (box.hasBox) {
            ImGui::SameLine();
            if (!box.resolved) ImGui::TextDisabled("%s", l10n::T("[volume ?]"));
            else if (box.shots == 0) ImGui::TextColored(ImVec4(0.5f, 0.9f, 0.5f, 1.0f), "%s", l10n::T("[FIRED]"));
            else if (box.armed) ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1.0f), "%s", l10n::T("[ARMED - walk in]"));
            else ImGui::TextDisabled("%s", l10n::T("[volume-gated]"));
            ImGui::SameLine();
            ImGui::PushID(ev.name);
            forceClicked = ImGui::SmallButton(l10n::Label(l10n::T("NOW!"), "force_now"));
            ImGui::PopID();
        }
        ImGui::SameLine();
        ImGui::TextDisabled("%s", mech);
        if (hoveredBtn) {
            char tip[512];
            if (danger)
                l10n::Fmt(tip, sizeof(tip), l10n::T("%1$s  |  %2$s\nCan wreck a save: Ctrl+click to trigger."), catName, mech);
            else
                l10n::Fmt(tip, sizeof(tip), l10n::T("%1$s  |  %2$s"), catName, mech);
            ImGui::SetTooltip("%s", tip);
        }
        if (clicked && (!danger || ImGui::GetIO().KeyCtrl)) CH::FireEvent(ev.name);
        if (forceClicked && (!danger || ImGui::GetIO().KeyCtrl)) EF::ForceNow(ev.name);
    }
    ImGui::EndChild();
}

}  // namespace ui::cheat_panes
