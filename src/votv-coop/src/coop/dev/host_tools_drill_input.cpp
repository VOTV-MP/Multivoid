// coop/dev/host_tools_drill_input.cpp -- see coop/dev/host_tools_drill_input.h.

#include "coop/dev/host_tools_drill_input.h"

#include "coop/dev/game_window.h"
#include "coop/dev/posted_click.h"
#include "harness/screenshot.h"
#include "ue_wrap/core/log.h"
#include "ui/native_pointer.h"

#include <windows.h>

#include <string>

namespace coop::dev::host_tools_drill::input {
namespace {

namespace GW = coop::dev::game_window;
namespace PC = coop::dev::posted_click;

constexpr int kCountBoxChars = 4;

PC::Aim  g_aim;
int      g_phase = 0;   // of the click in hand
unsigned g_held = 0;    // the key posted down and not yet up, 0 for none

}  // namespace

bool Press(void* widget, const char* what, const char*& invalid) {
    invalid = nullptr;
    if (!widget && g_phase < 3) return false;   // the click may be what removes the widget
    constexpr const char* kNoWindow = "the game window was not found to post to";
    switch (g_phase) {
    case 0:
        switch (PC::AimAtWidget(g_aim, widget)) {
        case PC::Aimed::Wait: break;
        case PC::Aimed::NoWindow: invalid = kNoWindow; break;
        case PC::Aimed::Covered: invalid = PC::kCoveredText; break;
        case PC::Aimed::On: g_phase = 1; break;
        }
        return false;
    case 1:
        switch (PC::PostDown(g_aim, widget)) {
        case PC::Pressed::Sent: g_phase = 2; break;
        case PC::Pressed::Moved: g_phase = 0; break;
        case PC::Pressed::NoWindow: invalid = kNoWindow; break;
        }
        return false;
    case 2:
        switch (PC::AwaitPress(g_aim, widget, what)) {
        case PC::Landing::Wait: break;
        case PC::Landing::Lost: g_phase = 0; break;
        case PC::Landing::GaveUp: invalid = PC::kNeverPressedText; break;
        case PC::Landing::Landed:
            if (!PC::PostUp(g_aim)) invalid = kNoWindow;
            else g_phase = 3;
            break;
        }
        return false;
    default:
        if (!PC::ClickHandled(g_aim)) return false;
        invalid = PC::LostClick(false);
        return !invalid;
    }
}

void Forget() {
    g_phase = 0;
    PC::Forget(g_aim);
}

bool Type(const char* text) {
    for (const char* c = text; *c; ++c)
        if (!GW::PostChar(static_cast<wchar_t>(*c))) return false;
    return true;
}

bool Erase(int count) {
    // The character itself, as Type posts: a posted Backspace key becomes its character only when the game reads the key, so
    // it lands behind the letters typed after it.
    for (int i = 0; i < count; ++i)
        if (!GW::PostChar(L'\b')) return false;
    return true;
}

bool EraseAll() { return GW::PostKeyPress(VK_END) && Erase(kCountBoxChars); }

bool Key(unsigned vk) { return GW::PostKeyPress(vk); }

bool Hold(unsigned vk) {
    if (!GW::PostKeyDown(vk)) return false;
    g_held = vk;
    return true;
}

bool LetGo() {
    const unsigned vk = g_held;
    g_held = 0;
    return vk == 0 || GW::PostKeyUp(vk);
}

bool Pending() {
    const HWND window = GW::GameWindow();
    MSG m;
    return window && (::PeekMessageW(&m, window, WM_KEYFIRST, WM_KEYLAST, PM_NOREMOVE) != 0);
}

void Release() {
    LetGo();
    ui::native_pointer::Release();
}

void Shot(const char* tab, bool host) {
    std::string name = std::string("host-tools-") + (host ? "host-" : "guest-") + tab + ".png";
    const std::wstring file(name.begin(), name.end());
    const bool ok = harness::screenshot::CaptureNamed(file.c_str());
    UE_LOGI("host_tools_drill: shot coop-screenshots/%ls %s", file.c_str(), ok ? "written" : "NOT written");
}

}  // namespace coop::dev::host_tools_drill::input
