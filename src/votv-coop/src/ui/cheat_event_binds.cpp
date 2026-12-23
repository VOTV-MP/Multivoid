// ui/cheat_event_binds.cpp -- the keys bound to events in the Events pane (see ui/cheat_event_binds.h), saved in
// multivoid.ini as ui.event_binds. The window procedure only records a press: it captures a key for a Bind click and
// recognises a press of a bound key, and everything that touches the game -- judging a new bind against Multivoid's own
// keys and the game's, and firing the event -- runs on the game thread, posted through ue_wrap/core/game_thread Post. A key
// the game binds itself is refused (coop/input/game_key_use), so a bound key never takes the player's own control away.

#include "ui/cheat_event_binds.h"

#include "coop/cheats/cheat_request.h"
#include "coop/cheats/cheat_run.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/dev_gate.h"
#include "coop/dev/event_force.h"
#include "coop/dev/event_trigger.h"
#include "coop/input/game_key_use.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ui/overlay_hotkeys.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace ui::cheat_panes {

coop::subscription::SubscriberList<> bindsChanged{"event_binds::changed"};

namespace {

namespace ET = coop::dev::event_trigger;
namespace EF = coop::dev::event_force;
namespace CH = coop::cheats;
namespace GK = coop::input::game_key_use;
namespace GT = ue_wrap::game_thread;
using Refusal = BindRefusal;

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


std::mutex g_bindMutex;
std::unordered_map<std::string, KeyBind> g_binds;  // guarded by g_bindMutex
std::string g_captureEvent;                        // guarded by g_bindMutex
CaptureOwner g_captureOwner = CaptureOwner::Menu;  // guarded by g_bindMutex: who began the running catch
Refusal g_refusal;                                 // guarded by g_bindMutex
std::atomic<bool> g_capturing{false};
std::atomic<bool> g_hasBinds{false};
// The saved binds were judged against the game's keys and none is taken until they were: a bind the game's table
// refuses must not fire in the meantime.
std::atomic<bool> g_validated{false};
// Saved binds wait for TickEventBinds to judge them (the game's key table has no signal for when it can be read, so it is
// tried each second, bounded); pending until judged or given up. The retry state is the game thread's.
std::atomic<bool> g_validatePending{false};
std::atomic<bool> g_validateGaveUp{false};
int g_validateTries = 0;
uint64_t g_validateNextAt = 0;
constexpr int kValidateMaxTries = 10;
constexpr uint64_t kValidateEveryMs = 1000;
std::once_flag g_bindsLoadedOnce;

std::atomic<uint32_t> g_nAccepted{0};
std::atomic<uint32_t> g_nRefused{0};
std::atomic<uint32_t> g_nFired{0};
std::atomic<uint32_t> g_nFiredOffGameThread{0};
std::atomic<uint16_t> g_drillPost{0};
std::atomic<uint32_t> g_nPostMet{0};
std::atomic<uint32_t> g_nPostTaken{0};
std::atomic<uint32_t> g_nSaveRefused{0};

// Developer red arms (dev rows, BOTH peers), read once: the cheat drill must FAIL under each.
bool ConflictCheckOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::event_bind_conflict_check_off);
    return off;
}
bool OpenCheckOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::event_bind_open_check_off);
    return off;
}
bool FireInPlace() {
    static const bool inPlace = coop::config::ResolveFlag(coop::config_registry::rows::event_bind_direct_fire);
    return inPlace;
}

// Says the binds changed (bindsChanged). Posted, since a writer may run on the window procedure's thread; no caller holds
// g_bindMutex here.
void Changed() { GT::Post([] { bindsChanged.Call(); }); }

// Ends the running catch. Under g_bindMutex.
void EndCaptureLocked() {
    g_captureEvent.clear();
    g_capturing.store(false, std::memory_order_release);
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

// What Multivoid's own keys, the event's own rules and the game's say of `b` for `eventName`, in that order, the game's
// from `table` (read once by the caller). Multivoid's keys ignore modifiers, so no combination on one is free, and Alt+F4 is
// Windows'. A dangerous event's button asks for Ctrl+click, so its key must be a Ctrl combination (a press of it then
// holds Ctrl: the same rule). The ping's key is the one that gives way: a saved bind on it is kept, and its press is the
// event's. The dev row skips the game's question (the cheat drill's red arm).
Refusal Judge(const std::string& eventName, const KeyBind& b, bool wasSaved, const GK::Table& table) {
    Refusal r;
    r.eventName = eventName;
    r.wasSaved = wasSaved;
    r.keyText = FormatBind(b);
    r.baseKeyText = VkShortName(b.vk);
    r.ours = ui::overlay_hotkeys::FunctionOnKey(b.vk, b.mods);
    if (wasSaved && r.ours == ui::overlay_hotkeys::Function::Ping) r.ours = ui::overlay_hotkeys::Function::None;
    if (r.ours != ui::overlay_hotkeys::Function::None) return r;
    const ET::EventInfo* const ev = FindEventByName(eventName);
    if (ev && ev->risk == ET::Risk::Dangerous && (b.mods & kModCtrl) == 0) {
        r.needsCtrl = true;
        return r;
    }
    if (ConflictCheckOff()) return r;
    const GK::Verdict v = GK::Check(table, b.vk, b.mods);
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
    if (r.needsCtrl) {
        UE_LOGI("event_binds: %s %s on %s: a dangerous event is bound only with Ctrl held", what, r.eventName.c_str(),
                r.keyText.c_str());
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

// One attempt at judging the binds read from the ini, on the game thread, against the game's keys (the table read once for
// all of them): one the game or Multivoid binds is removed (and said), and until this has judged none fires. False when
// the game's key table could not be read, the saved binds untouched in the file and in memory.
bool ValidateLoadedBinds() {
    const GK::Table table = GK::ReadTable();
    if (!table.readable && !ConflictCheckOff()) return false;
    std::unordered_map<std::string, KeyBind> snap;
    {
        std::lock_guard<std::mutex> lk(g_bindMutex);
        snap = g_binds;
    }
    std::vector<std::string> drop;
    Refusal first;
    for (const auto& [name, b] : snap) {
        const Refusal r = Judge(name, b, true, table);
        if (!r.Active()) continue;
        LogRefusal(r);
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
    Changed();
    return true;
}

// Judge the binds again from the next frame tail: the retry state starts over. Game thread.
void RestartValidation() {
    g_validateTries = 0;
    g_validateNextAt = 0;
    g_validateGaveUp.store(false, std::memory_order_release);
    g_validatePending.store(true, std::memory_order_release);
    Changed();
}

// A voice key row changed (voice.ptt_key, voice.whisper_key, voice.mute_key): the saved binds are judged again, so a bind on
// the key voice now takes is removed rather than both firing on one press. The config notifier calls this on the game
// thread, where a SetValue made synchronously from a subscriber is refused (config.h, Subscribe), and the judgement saves,
// so it is posted. When the game's key table does not read, the binds are off until the retry has judged them.
void OnVoiceKeyRowChanged() {
    GT::Post([] {
        if (!g_hasBinds.load(std::memory_order_acquire) || ValidateLoadedBinds()) return;
        g_validated.store(false, std::memory_order_release);
        RestartValidation();
    });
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
        // A voice key that changes under a saved bind judges the binds again (OnVoiceKeyRowChanged).
        namespace CR = coop::config_registry;
        coop::config::Subscribe(CR::rows::voice_ptt_key, &OnVoiceKeyRowChanged);
        coop::config::Subscribe(CR::rows::voice_radio_ptt_key, &OnVoiceKeyRowChanged);
        coop::config::Subscribe(CR::rows::voice_whisper_key, &OnVoiceKeyRowChanged);
        coop::config::Subscribe(CR::rows::voice_mute_key, &OnVoiceKeyRowChanged);
        // Nothing saved is nothing to judge; saved binds wait for the frame tail's read of the game's keys.
        if (any) g_validatePending.store(true, std::memory_order_release);
        else g_validated.store(true, std::memory_order_release);
        Changed();
    });
}

// The game thread's half of a Bind click: the key was only recorded by the window procedure. A key Multivoid or the game
// binds is refused and the pane says which; any other is bound, taking the key from another event.
void CommitCapturedBind(const std::string& eventName, const KeyBind& b) {
    const Refusal r = Judge(eventName, b, false, GK::ReadTable());
    if (r.Active()) {
        LogRefusal(r);
        ++g_nRefused;
        {
            std::lock_guard<std::mutex> lk(g_bindMutex);
            g_refusal = r;
        }
        Changed();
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
    Changed();
    // A bind accepted while the saved ones are still unjudged proves the table reads now: judge them again, even after the
    // retry gave up, or this bind would never fire.
    if (!g_validated.load(std::memory_order_acquire)) RestartValidation();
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

// Whether a press of `pressed` is an event bind's on this peer, `eventName` then its event: a live bind of an event this
// player may fire. A player is offered only the events OpenToPlayers allows (the host judges the request again); the dev
// row (red arm) skips this client-side question.
bool TakenByEventBind(const KeyBind& pressed, std::string& eventName) {
    if (pressed.vk == 0 || pressed.vk == VK_F1 || IsBareModifierVk(pressed.vk)) return false;
    if (!EventBindsLive()) return false;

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
    return coop::dev_gate::Allowed() || OpenCheckOff() || CH::OpenToPlayers(*ev);
}

}  // namespace

void BeginEventBindCapture(const char* eventName, CaptureOwner owner) {
    EnsureBindsLoaded();
    {
        std::lock_guard<std::mutex> lk(g_bindMutex);
        g_captureEvent = eventName;
        g_captureOwner = owner;
        g_refusal = Refusal{};
        g_capturing.store(true, std::memory_order_release);
    }
    Changed();
}

void ClearEventBind(const char* eventName) {
    EnsureBindsLoaded();
    std::string serialized;
    bool changed = false;
    bool ended = false;
    {
        std::lock_guard<std::mutex> lk(g_bindMutex);
        if (g_binds.erase(eventName) > 0) {
            changed = true;
            g_hasBinds.store(!g_binds.empty(), std::memory_order_release);
            serialized = SerializeBindsLocked();
        }
        if (g_capturing.load(std::memory_order_relaxed) && g_captureEvent == eventName) {
            EndCaptureLocked();
            ended = true;
        }
    }
    if (changed) SaveSerializedBinds(serialized);
    if (changed || ended) Changed();
}

void CancelEventBindCapture() {
    if (!g_capturing.load(std::memory_order_relaxed)) return;
    {
        std::lock_guard<std::mutex> lk(g_bindMutex);
        if (!g_capturing.load(std::memory_order_relaxed)) return;
        EndCaptureLocked();
    }
    Changed();
}

void CancelEventBindCaptureOf(CaptureOwner owner) {
    if (!g_capturing.load(std::memory_order_relaxed)) return;
    {
        std::lock_guard<std::mutex> lk(g_bindMutex);
        if (!g_capturing.load(std::memory_order_relaxed) || g_captureOwner != owner) return;
        EndCaptureLocked();
    }
    Changed();
}

bool RecordEventBindKey(uint16_t vk, uint8_t mods) {
    if (!g_capturing.load(std::memory_order_acquire)) return false;
    if (vk == VK_F1 || vk == VK_ESCAPE) {
        CancelEventBindCapture();
        return true;
    }
    if (vk == 0 || IsBareModifierVk(vk)) return true;
    std::string eventName;
    {
        std::lock_guard<std::mutex> lk(g_bindMutex);
        if (!g_capturing.load(std::memory_order_relaxed) || g_captureEvent.empty()) return false;
        eventName = std::move(g_captureEvent);
        EndCaptureLocked();
    }
    Changed();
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

bool EventBindsLive() {
    EnsureBindsLoaded();
    return g_hasBinds.load(std::memory_order_acquire) && g_validated.load(std::memory_order_acquire);
}

void TickEventBinds() {
    if (!g_validatePending.load(std::memory_order_acquire)) return;
    const uint64_t now = ::GetTickCount64();
    if (now < g_validateNextAt) return;
    g_validateNextAt = now + kValidateEveryMs;
    if (ValidateLoadedBinds()) {
        g_validatePending.store(false, std::memory_order_release);
        return;
    }
    if (++g_validateTries < kValidateMaxTries) return;
    g_validatePending.store(false, std::memory_order_release);
    g_validateGaveUp.store(true, std::memory_order_release);
    UE_LOGE("event_binds: the game's key table did not read in %d tries; the saved binds stay off for this run",
            kValidateMaxTries);
    Changed();
}

bool PressEventBindKey(uint16_t vk, uint8_t mods, bool repeat) {
    std::string eventName;
    if (!TakenByEventBind(KeyBind{vk, mods}, eventName)) return false;
    if (repeat) return true;   // a held bound key: taken, and fired only by its first press
    if (!CH::CanAsk()) return true;
    // Posted to the game thread: the window procedure only records the press. The dev row (red arm) fires in place.
    if (FireInPlace())
        FireBoundEvent(eventName);
    else
        GT::Post([eventName = std::move(eventName)] { FireBoundEvent(eventName); });
    return true;
}

bool TryTriggerEventBind(uint16_t vk, bool repeat) { return PressEventBindKey(vk, ReadCurrentMods(), repeat); }

void WatchDrillPost(uint16_t vk) { g_drillPost.store(vk, std::memory_order_relaxed); }
uint16_t DrillPost() { return g_drillPost.load(std::memory_order_relaxed); }
void CountDrillPost(bool taken) {
    if (taken) g_nPostTaken.fetch_add(1, std::memory_order_relaxed);
    g_nPostMet.fetch_add(1, std::memory_order_release);
}

EventBindStats ReadEventBindStats() {
    EventBindStats s;
    s.postMet = g_nPostMet.load(std::memory_order_acquire);
    s.postTaken = g_nPostTaken.load(std::memory_order_relaxed);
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

bool EventBindOnKey(uint16_t vk) {
    std::string eventName;
    return TakenByEventBind(KeyBind{vk, 0}, eventName);
}

std::string DevSaveBinds() {
    EnsureBindsLoaded();
    std::lock_guard<std::mutex> lk(g_bindMutex);
    return SerializeBindsLocked();
}

void DevRestoreBinds(const std::string& saved) {
    EnsureBindsLoaded();
    unsigned refused = 0;
    auto parsed = ParseBinds(saved, refused);
    std::string serialized;
    {
        std::lock_guard<std::mutex> lk(g_bindMutex);
        g_binds = std::move(parsed);
        g_hasBinds.store(!g_binds.empty(), std::memory_order_release);
        serialized = SerializeBindsLocked();
    }
    SaveSerializedBinds(serialized);
    Changed();
}

std::string EventBindRefusedActions() {
    std::lock_guard<std::mutex> lk(g_bindMutex);
    if (!g_refusal.Active()) return {};
    return g_refusal.ours != ui::overlay_hotkeys::Function::None ? ui::overlay_hotkeys::Name(g_refusal.ours) : g_refusal.why.actions;
}

BindView ReadBindView() {
    EnsureBindsLoaded();
    BindView v;
    std::lock_guard<std::mutex> lk(g_bindMutex);
    for (const auto& [name, b] : g_binds)
        if (b.vk != 0) v.keyText.emplace(name, FormatBind(b));
    if (g_capturing.load(std::memory_order_relaxed)) v.capturing = g_captureEvent;
    v.refusal = g_refusal;
    v.checking = !g_binds.empty() && !g_validated.load(std::memory_order_acquire) && !g_validateGaveUp.load(std::memory_order_acquire);
    v.unavailable = !g_binds.empty() && g_validateGaveUp.load(std::memory_order_acquire);
    return v;
}

}  // namespace ui::cheat_panes
