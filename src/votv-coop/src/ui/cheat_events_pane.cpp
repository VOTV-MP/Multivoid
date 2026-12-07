// ui/cheat_events_pane.cpp -- F1 > Host tools > Events (and, when the host allows it, Player tools > Events).
//
// The game's events, grouped by kind, each a button that triggers it: the table coop/dev/event_trigger keeps from the
// game's own event list. A trigger is coop::cheats::FireEvent -- run at once by the host (its watch broadcasts the fire
// and every client replays it), asked of the host by a client. A player is offered only the events that do not move
// players or advance the story. On the host, an event that arms a level volume also gets a NOW! button that completes
// it, and a dangerous event asks for Ctrl+click.

#include "ui/cheat_panes.h"

#include "coop/cheats/cheat_request.h"
#include "coop/cheats/cheat_run.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/dev_gate.h"
#include "coop/dev/event_force.h"
#include "coop/dev/event_trigger.h"
#include "l10n/l10n.h"
#include "ui/scale.h"

#include "imgui.h"

#include <windows.h>

#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>

namespace ui::cheat_panes {
namespace {

using ui::scale::S;
namespace ET = coop::dev::event_trigger;
namespace EF = coop::dev::event_force;
namespace CH = coop::cheats;

enum ModBits : uint8_t {
    kModCtrl  = 1u << 0,
    kModShift = 1u << 1,
    kModAlt   = 1u << 2,
};

struct KeyBind {
    uint16_t vk = 0;
    uint8_t mods = 0;
    bool operator==(const KeyBind& o) const { return vk == o.vk && mods == o.mods; }
};

std::mutex g_bindMutex;
std::unordered_map<std::string, KeyBind> g_binds;  // guarded by g_bindMutex
std::string g_captureEvent;                        // guarded by g_bindMutex
std::atomic<bool> g_capturing{false};
std::atomic<bool> g_hasBinds{false};
std::once_flag g_bindsLoadedOnce;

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
    coop::config::SetValue(coop::config_registry::rows::ui_event_binds, s.c_str());
}

void EnsureBindsLoaded() {
    std::call_once(g_bindsLoadedOnce, [] {
        const std::string raw = coop::config::ResolveString(coop::config_registry::rows::ui_event_binds);
        if (raw.empty()) return;

        std::unordered_map<std::string, KeyBind> parsed;
        size_t pos = 0;
        while (pos < raw.size()) {
            size_t comma = raw.find(',', pos);
            if (comma == std::string::npos) comma = raw.size();
            const std::string item = raw.substr(pos, comma - pos);
            pos = comma + 1;

            const size_t eq = item.find('=');
            if (eq == std::string::npos || eq == 0) continue;
            const std::string name = item.substr(0, eq);
            const std::string val  = item.substr(eq + 1);
            if (!FindEventByName(name) || val.empty()) continue;

            KeyBind b{};
            const size_t colon = val.find(':');
            char* endp = nullptr;
            if (colon != std::string::npos) {
                if (colon == 0 || colon + 1 >= val.size()) continue;
                const unsigned long m = std::strtoul(val.substr(0, colon).c_str(), &endp, 10);
                if (!endp || *endp != '\0') continue;
                const unsigned long v = std::strtoul(val.substr(colon + 1).c_str(), &endp, 10);
                if (!endp || *endp != '\0' || v == 0 || v > 0xFFFFu) continue;
                b.mods = static_cast<uint8_t>(m & (kModCtrl | kModShift | kModAlt));
                b.vk   = static_cast<uint16_t>(v);
            } else {
                const unsigned long v = std::strtoul(val.c_str(), &endp, 10);
                if (!endp || *endp != '\0' || v == 0 || v > 0xFFFFu) continue;
                b.vk = static_cast<uint16_t>(v);
            }
            if (b.vk == VK_F1 || IsBareModifierVk(b.vk)) continue;
            parsed[name] = b;
        }

        std::lock_guard<std::mutex> lk(g_bindMutex);
        g_binds = std::move(parsed);
        g_hasBinds.store(!g_binds.empty(), std::memory_order_release);
    });
}

void StartOrToggleCapture(const char* eventName) {
    EnsureBindsLoaded();
    std::lock_guard<std::mutex> lk(g_bindMutex);
    if (g_capturing.load(std::memory_order_relaxed) && g_captureEvent == eventName) {
        g_captureEvent.clear();
        g_capturing.store(false, std::memory_order_release);
        return;
    }
    g_captureEvent = eventName;
    g_capturing.store(true, std::memory_order_release);
}

void ClearBind(const char* eventName) {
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

}  // namespace

bool HandleEventBindCapture(unsigned msg, uintptr_t wParam, intptr_t lParam) {
    if (!g_capturing.load(std::memory_order_acquire)) return false;
    if (msg != WM_KEYDOWN && msg != WM_SYSKEYDOWN) return false;

    const uint16_t vk = static_cast<uint16_t>(wParam);
    if (vk == VK_F1) {
        CancelEventBindCapture();
        return false;
    }
    if ((lParam & (1 << 30)) != 0) return true;

    if (vk == VK_ESCAPE) {
        CancelEventBindCapture();
        return true;
    }
    if (IsBareModifierVk(vk)) return true;

    const KeyBind newBind{vk, ReadCurrentMods()};
    std::string serialized;
    {
        std::lock_guard<std::mutex> lk(g_bindMutex);
        if (!g_capturing.load(std::memory_order_relaxed) || g_captureEvent.empty()) return false;

        for (auto it = g_binds.begin(); it != g_binds.end();) {
            if (it->first != g_captureEvent && it->second == newBind)
                it = g_binds.erase(it);
            else
                ++it;
        }
        g_binds[g_captureEvent] = newBind;
        g_captureEvent.clear();
        g_capturing.store(false, std::memory_order_release);
        g_hasBinds.store(true, std::memory_order_release);
        serialized = SerializeBindsLocked();
    }
    SaveSerializedBinds(serialized);
    return true;
}

void CancelEventBindCapture() {
    if (!g_capturing.load(std::memory_order_relaxed)) return;
    std::lock_guard<std::mutex> lk(g_bindMutex);
    g_captureEvent.clear();
    g_capturing.store(false, std::memory_order_release);
}

bool TryTriggerEventBind(uint16_t vk) {
    if (vk == 0 || vk == VK_F1 || IsBareModifierVk(vk)) return false;
    EnsureBindsLoaded();
    if (!g_hasBinds.load(std::memory_order_acquire)) return false;

    const KeyBind pressed{vk, ReadCurrentMods()};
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
    if (authority && EF::StatusFor(ev->name).hasBox)
        EF::ForceNow(ev->name);
    else
        CH::FireEvent(ev->name);
    return true;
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
    static char filter[32] = {};
    ImGui::SetNextItemWidth(S(180.f));
    ImGui::InputTextWithHint("##evfilter", l10n::T("Search events..."), filter, sizeof(filter));
    const std::string status = CH::StatusLine(CH::LastStatus());
    if (!status.empty()) {
        ImGui::SameLine();
        ImGui::TextDisabled("%s", status.c_str());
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

        if (ImGui::Button(bindLabel, ImVec2(S(78.f), 0))) StartOrToggleCapture(ev.name);
        if (isCap || hasBind) ImGui::PopStyleColor(2);
        if (hasBind && ImGui::IsItemClicked(ImGuiMouseButton_Right)) ClearBind(ev.name);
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
            if (ImGui::Button("x##clear", ImVec2(clearW, 0))) ClearBind(ev.name);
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