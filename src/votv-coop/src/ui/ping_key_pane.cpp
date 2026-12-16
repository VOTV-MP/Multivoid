// ui/ping_key_pane.cpp -- see ui/ping_key_pane.h.

#include "ui/ping_key_pane.h"

#include "l10n/l10n.h"

#include "coop/comms/ping.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/input/game_key_use.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ui/f1_search.h"
#include "ui/help_marker.h"
#include "ui/key_name.h"
#include "ui/overlay_hotkeys.h"

#include "imgui.h"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <mutex>
#include <string>

namespace ui::ping_key_pane {
namespace {

namespace GK = coop::input::game_key_use;
namespace HK = ui::overlay_hotkeys;

const ui::f1_search::Entry kSearch[] = {
    {"Interface", "Ping", "ping_key", L10N_MARK("Ping key"),
     L10N_MARK("The key that marks the spot you look at for every player. Click it, then press a key or a mouse "
               "button."),
     "ping mark marker point spot location alt middle mouse key bind rebind hotkey"},
};
const ui::f1_search::Registrar kSearchReg(kSearch);

std::atomic<bool>     g_capturing{false};
std::atomic<uint32_t> g_taken{0};
std::atomic<uint32_t> g_refused{0};

// The last key refused, as data: the page words it in the player's language on the render thread.
struct Refusal {
    bool          on = false;
    std::string   key;
    HK::Function  ours = HK::Function::None;
    GK::Kind      kind = GK::Kind::Free;
    std::string   actions;
};
std::mutex g_refusalMu;
Refusal    g_refusal;  // guarded by g_refusalMu

bool IsMouse(int vk) { return vk == VK_MBUTTON || vk == VK_XBUTTON1 || vk == VK_XBUTTON2; }

// A key that is only ever held with another: the capture waits on past it. Alt is not one: alone, it is the tap.
bool IsBareModifier(WPARAM vk) {
    switch (vk) {
        case VK_SHIFT: case VK_CONTROL: case VK_LSHIFT: case VK_RSHIFT: case VK_LCONTROL: case VK_RCONTROL:
        case VK_LWIN: case VK_RWIN: case VK_CAPITAL: case VK_NUMLOCK: case VK_SCROLL:
            return true;
        default:
            return false;
    }
}

// GAME THREAD: the pressed key judged, then saved or refused. The tap of Alt and the mouse buttons are not in the
// game's key table (the tap is never a held Alt; the table holds keyboard rows only), so only a keyboard key is read.
void Commit(int vk) {
    Refusal r;
    r.key = ui::key_name::Name(vk);
    if (vk != VK_MENU && !IsMouse(vk)) {
        r.ours = HK::FunctionOnKey(static_cast<uint16_t>(vk), 0);
        if (r.ours == HK::Function::Ping) r.ours = HK::Function::None;  // the key it already is
        if (r.ours == HK::Function::None) {
            const GK::Verdict v = GK::Check(GK::ReadTable(), static_cast<uint16_t>(vk), 0);
            r.kind = v.kind;
            r.actions = v.actions;
        }
    }
    r.on = r.ours != HK::Function::None || r.kind != GK::Kind::Free;
    if (r.on) {
        g_refused.fetch_add(1, std::memory_order_relaxed);
        UE_LOGI("ping_key: did not bind %s: %s", r.key.c_str(),
                r.ours != HK::Function::None ? HK::Name(r.ours) : r.actions.empty() ? "unreadable" : r.actions.c_str());
    } else {
        coop::config::SetValue(coop::config_registry::rows::ping_key, coop::ping::KeyText(vk).c_str());
        g_taken.fetch_add(1, std::memory_order_relaxed);
        UE_LOGI("ping_key: bound %s (%s)", r.key.c_str(), coop::ping::KeyText(vk).c_str());
    }
    std::lock_guard<std::mutex> lk(g_refusalMu);
    g_refusal = r;
}

// The refusal in the player's language, or empty.
std::string RefusalText() {
    Refusal r;
    {
        std::lock_guard<std::mutex> lk(g_refusalMu);
        r = g_refusal;
    }
    if (!r.on) return {};
    char body[320];
    if (r.ours != HK::Function::None)
        l10n::Fmt(body, sizeof(body), l10n::T("%1$s is Multivoid's own key for %2$s."), r.key.c_str(),
                  l10n::T(HK::Purpose(r.ours)));
    else if (r.kind == GK::Kind::Unreadable)
        std::snprintf(body, sizeof(body), "%s", l10n::T("The game's own keys could not be read, so no key can be "
                                                        "checked. Try again in a moment."));
    else
        l10n::Fmt(body, sizeof(body), l10n::T("%1$s is the game's key for \"%2$s\"."), r.key.c_str(),
                  r.actions.c_str());
    return body;
}

}  // namespace

void BeginCapture() {
    {
        std::lock_guard<std::mutex> lk(g_refusalMu);
        g_refusal = Refusal{};
    }
    g_capturing.store(true, std::memory_order_release);
}

void CancelCapture() { g_capturing.store(false, std::memory_order_release); }

bool HandleCapture(unsigned msg, uintptr_t wParam, intptr_t lParam) {
    if (!g_capturing.load(std::memory_order_acquire)) return false;
    int vk = 0;
    switch (msg) {
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        if (wParam == VK_F1) {  // the menu's own key: it closes the menu, and the capture with it
            CancelCapture();
            return false;
        }
        if ((lParam & (1 << 30)) != 0) return true;  // a held key repeating
        if (wParam == VK_ESCAPE) {
            CancelCapture();
            return true;
        }
        if (IsBareModifier(wParam)) return true;
        vk = static_cast<int>(wParam);
        break;
    case WM_MBUTTONDOWN:
        vk = VK_MBUTTON;
        break;
    case WM_XBUTTONDOWN:
        vk = GET_XBUTTON_WPARAM(wParam) == XBUTTON1 ? VK_XBUTTON1 : VK_XBUTTON2;
        break;
    default:
        return false;
    }
    if (!g_capturing.exchange(false, std::memory_order_acq_rel)) return false;
    ue_wrap::game_thread::Post([vk] { Commit(vk); });
    return true;
}

Stats ReadStats() {
    return Stats{g_taken.load(std::memory_order_relaxed), g_refused.load(std::memory_order_relaxed)};
}

void Render() {
    const auto& row = coop::config_registry::rows::ping_key;
    const int vk = coop::ping::KeyFromText(coop::config::ResolveString(row));
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(l10n::T("Ping key"));
    ui::f1_search::Anchor("ping_key");
    ImGui::SameLine();
    const bool capturing = g_capturing.load(std::memory_order_acquire);
    const std::string shown = capturing     ? std::string(l10n::T("Press a key or a mouse button (Esc cancels)"))
                              : vk == 0       ? std::string(l10n::T("off"))
                              : vk == VK_MENU ? std::string(l10n::T("Alt (tap)"))
                                              : ui::key_name::Name(vk);
    if (ImGui::Button(l10n::Label(shown.c_str(), "ping_key_bind")) && !capturing) BeginCapture();
    ImGui::SameLine();
    if (ImGui::Button(l10n::Label(l10n::T("Alt (default)"), "ping_key_alt"))) {
        CancelCapture();
        coop::config::ResetValue(row);
    }
    ImGui::SameLine();
    if (ImGui::Button(l10n::Label(l10n::T("Off"), "ping_key_off"))) {
        CancelCapture();
        coop::config::SetValue(row, "off");
    }
    ImGui::SameLine();
    ui::help_marker::HelpMarker(L10N_MARK("Press the key while looking at a spot to mark it for every player: a "
                                          "ring that walls do not hide, and an arrow at the screen's edge when it is "
                                          "off screen. Once every 5 seconds. On Alt, only a quick tap of Alt by itself "
                                          "pings, so the game's own Alt keys are left alone."));
    const std::string note = RefusalText();
    if (!note.empty()) ImGui::TextColored(ImVec4(1.f, 0.6f, 0.4f, 1.f), "%s", note.c_str());
    ImGui::TextDisabled("%s", l10n::T("A key the game or Multivoid already uses cannot be the ping key. A key also "
                                      "pings while you type in the game's own screens, so a mouse button or Alt is "
                                      "the safest choice."));
}

}  // namespace ui::ping_key_pane
