// coop/dev/ping_key_drill.cpp -- the ping drill's key arms, on the client: see coop/dev/ping_drill.h. Keys are posted to the
// game window, so they reach the key through the window filter as a player's do.

#include "ping_drill_detail.h"

#include "coop/comms/ping.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/game_window.h"
#include "coop/input/input_owner.h"
#include "coop/input/key_token.h"
#include "coop/player/players_registry.h"
#include "coop/voice/voice_chat.h"
#include "mod_settings_drill_detail.h"   // pause::SendEscape
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/desk/device_screen.h"
#include "ue_wrap/devices/laptop_widget.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ui/chat/chat_bar.h"
#include "ui/host_tools/event_binds.h"
#include "ui/native_dialog.h"
#include "ui/pause_menu_state.h"
#include "ui/ping_key.h"
#include "ui/window_filter.h"

#include <windows.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace coop::dev::ping_drill::key {
namespace {

namespace RV = coop::rig_verdict;
namespace CP = coop::ping;
namespace CF = coop::config;
namespace CR = coop::config_registry;
namespace GW = coop::dev::game_window;
namespace KT = coop::input::key_token;
namespace PM = ui::pause_menu_state;
namespace R  = ue_wrap::reflection;
namespace PS = coop::dev::mod_settings_drill::detail::pause;

constexpr uint64_t kBoundMs = 30000;   // a step that waits longer ends INVALID
constexpr int kUpTicks = 2;            // a raised gate has stood this long before the key is posted
constexpr const char* kDialogTag = "ping-drill";

// ---- the gates an arm raises --------------------------------------------------------------------------------------------

void* Me() { return coop::players::Registry::Get().Local(); }

bool OpenChat() { ui::chat_bar::Open(); return true; }
bool ChatUp() { return ui::chat_bar::IsOpen(); }
void CloseChat() { ui::chat_bar::Close(); }

bool EnterLaptop() { return ue_wrap::device_screen::EnterInterface(Me(), ue_wrap::laptop_widget::Widget()); }
bool LaptopUp() { return coop::input::input_owner::InterfaceOwnsInput(); }
void LeaveLaptop() { ue_wrap::device_screen::ForceExitInterface(Me()); }

bool OpenPause() { return PS::SendEscape(); }
bool PauseUp() { return PM::IsPauseMenuOpen(); }
void ClosePause() {
    void* const menu = ue_wrap::ui_menu::PauseMenu();
    void* const fn = menu ? R::FindFunction(R::ClassOf(menu), L"resume") : nullptr;
    if (!fn) return;
    const int32_t size = R::FunctionFrameSize(fn);
    std::vector<uint8_t> frame(size > 0 ? static_cast<size_t>(size) : 0, 0u);
    R::CallFunction(menu, fn, frame.empty() ? nullptr : frame.data());
}

bool OpenDialog() {
    ui::native_dialog::Spec spec;
    spec.tag = kDialogTag;
    spec.title = "Ping drill";
    spec.body.push_back({"A dialog of the mod stands over the world."});
    spec.buttons.push_back({"Back", ui::native_dialog::Role::Back, nullptr});
    ui::native_dialog::Open(std::move(spec));
    return true;
}
bool DialogUp() { return ui::native_dialog::IsShown(); }
void CloseDialog() { ui::native_dialog::Close(kDialogTag); }

// The two key rows the arms write, as the config held them.
struct Row {
    const CR::StringRow* row;
    std::string          token;
    bool                 saved = false;
};
Row g_voiceRow{&CR::rows::voice_ptt_key, {}};
Row g_pingRow{&CR::rows::ping_key, {}};

bool Write(Row& r, int vk) {
    if (!r.saved) {
        r.token = CF::ResolveString(*r.row);
        r.saved = true;
    }
    return CF::SetValue(*r.row, KT::TokenOfVk(vk).c_str()) != CF::SetResult::Refused;
}

void WriteBack(Row& r) {
    if (!r.saved) return;
    r.saved = false;
    if (r.token == (r.row->row->defS ? r.row->row->defS : "")) CF::ResetValue(*r.row);
    else CF::SetValue(*r.row, r.token.c_str());
}

bool PutVoiceOnPingKey() { return Write(g_voiceRow, coop::ping::KeyVk()); }
bool VoiceOnPingKey() { return coop::voice_chat::PttKey() == coop::ping::KeyVk(); }
void TakeVoiceBack() { WriteBack(g_voiceRow); }

// A gate, raised and lowered, and the words the refusal under it must carry.
struct Arm {
    const char* name;
    const char* why;
    bool (*raise)();
    bool (*up)();
    void (*lower)();
};
constexpr Arm kArms[] = {
    {"the chat bar open", "the chat bar is already open", &OpenChat, &ChatUp, &CloseChat},
    {"the laptop", "a game interface holds input", &EnterLaptop, &LaptopUp, &LeaveLaptop},
    {"the pause menu", "the pause menu is open", &OpenPause, &PauseUp, &ClosePause},
    {"a dialog", "a dialog or window of the mod is up", &OpenDialog, &DialogUp, &CloseDialog},
    {"push to talk on the key", "push-to-talk", &PutVoiceOnPingKey, &VoiceOnPingKey, &TakeVoiceBack},
};
constexpr int kArmCount = static_cast<int>(sizeof(kArms) / sizeof(kArms[0]));

// ---- the steps ----------------------------------------------------------------------------------------------------------

enum class Step { Start, Cooldown, Aim, Pinged, Raise, Up, Judge, Down, Alt, AltReady, AltRight, AltLeft, Done };

Step     g_step = Step::Start;
uint64_t g_stepMs = 0;
int      g_ticks = 0;
int      g_arm = 0;
bool     g_raised = false;
bool     g_watching = false;         // the window filter counts the drill's Alt presses
uint32_t g_metBefore = 0;            // that count when the Right Alt was posted
ui::ping_key::Presses g_before;      // the key's presses when the drill's was posted

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
    g_ticks = 0;
}

void Within(const char* what) {
    if (::GetTickCount64() - g_stepMs > kBoundMs) detail::Finish(RV::Outcome::Invalid, "%s within the bound", what);
}

bool Press(int vk) {
    g_before = ui::ping_key::Seen();
    if (GW::PostKeyPress(static_cast<unsigned>(vk))) return true;
    detail::Finish(RV::Outcome::Invalid, "the game window was not found to post the key to");
    return false;
}

bool Counted() {
    const ui::ping_key::Presses now = ui::ping_key::Seen();
    return now.asked + now.refused > g_before.asked + g_before.refused;
}

// An Alt press as the window gets one: a system key named without a side, the right one carrying the extended bit.
bool PostAlt(bool right) {
    const HWND win = GW::GameWindow();
    if (!win) return false;
    const LPARAM down = 1 | (static_cast<LPARAM>(::MapVirtualKeyW(VK_MENU, MAPVK_VK_TO_VSC)) << 16) | (1LL << 29) |
                        (right ? (1LL << 24) : 0);
    return ::PostMessageW(win, WM_SYSKEYDOWN, VK_MENU, down) &&
           ::PostMessageW(win, WM_SYSKEYUP, VK_MENU, down | (1LL << 30) | (1LL << 31));
}

// The press under a raised gate is counted: it must be refused, in that gate's words.
void Judge(const Arm& arm) {
    const ui::ping_key::Presses now = ui::ping_key::Seen();
    if (now.asked != g_before.asked) {
        detail::Finish(RV::Outcome::Fail, "a press with %s pinged", arm.name);
        return;
    }
    if (!now.why || std::strcmp(now.why, arm.why) != 0) {
        detail::Finish(RV::Outcome::Fail, "a press with %s was refused as '%s', wanted '%s'", arm.name, now.why ? now.why : "",
                       arm.why);
        return;
    }
    UE_LOGI("[PING-DRILL] client: with %s the press was refused: %s", arm.name, now.why);
    arm.lower();
    Go(Step::Down);
}

}  // namespace

bool Tick() {
    ++g_ticks;
    float at[3] = {};
    switch (g_step) {
    case Step::Start:
        ui::window_filter::SetDrillForeground(true);   // the rig's window need not have the focus
        Go(Step::Cooldown);
        return false;
    case Step::Cooldown:
        if (::GetTickCount64() - detail::g_lastAskMs < detail::kBetweenPingsMs || CP::LiveAt(1, at)) {
            Within("the last mark did not end");
        } else if (!detail::AimDown(0.f)) {
            detail::Finish(RV::Outcome::Invalid, "the client has no controller to aim");
        } else {
            Go(Step::Aim);
        }
        return false;
    case Step::Aim:
        if (g_ticks < detail::kAimTicks) return false;
        if (Press(coop::ping::KeyVk())) Go(Step::Pinged);
        return false;
    case Step::Pinged: {
        const ui::ping_key::Presses now = ui::ping_key::Seen();
        if (now.refused != g_before.refused) {
            detail::Finish(RV::Outcome::Fail, "a press with nothing in the way was refused: %s", now.why ? now.why : "");
        } else if (now.asked == g_before.asked || !CP::LiveAt(1, at)) {
            Within("the posted key's ping did not come");
        } else {
            detail::g_lastAskMs = ::GetTickCount64();
            UE_LOGI("[PING-DRILL] client: the posted key pinged");
            Go(Step::Raise);
        }
        return false;
    }
    case Step::Raise:
        if (!kArms[g_arm].raise()) {
            detail::Finish(RV::Outcome::Invalid, "%s could not be raised", kArms[g_arm].name);
            return false;
        }
        g_raised = true;
        Go(Step::Up);
        return false;
    case Step::Up:
        if (!kArms[g_arm].up()) {
            g_ticks = 0;
            Within(kArms[g_arm].name);
        } else if (g_ticks >= kUpTicks && Press(coop::ping::KeyVk())) {
            Go(Step::Judge);
        }
        return false;
    case Step::Judge:
        if (Counted()) Judge(kArms[g_arm]);
        else Within("the posted key was not handled");
        return false;
    case Step::Down:
        if (kArms[g_arm].up()) {
            Within("a raised gate did not come down");
        } else {
            g_raised = false;
            Go(++g_arm < kArmCount ? Step::Raise : Step::Alt);
        }
        return false;
    case Step::Alt:
        if (!Write(g_pingRow, VK_LMENU)) {
            detail::Finish(RV::Outcome::Invalid, "ping.key would not take Left Alt");
            return false;
        }
        Go(Step::AltReady);
        return false;
    case Step::AltReady:
        // The ping's key follows the row by its change notice, which runs after the write.
        if (coop::ping::KeyVk() != VK_LMENU) {
            Within("the ping's key did not follow the row to Left Alt");
            return false;
        }
        g_before = ui::ping_key::Seen();
        // The filter counts the watched key as it meets it, the ping's or not: how a Right Alt that does nothing is waited for.
        ui::host_tools::event_binds::WatchDrillPost(VK_MENU);
        g_watching = true;
        g_metBefore = ui::host_tools::event_binds::ReadEventBindStats().postMet;
        if (!PostAlt(true)) {
            detail::Finish(RV::Outcome::Invalid, "the game window was not found to post Right Alt to");
            return false;
        }
        Go(Step::AltRight);
        return false;
    case Step::AltRight: {
        if (ui::host_tools::event_binds::ReadEventBindStats().postMet == g_metBefore) {
            Within("Right Alt was not handled");
            return false;
        }
        const ui::ping_key::Presses now = ui::ping_key::Seen();
        if (now.asked != g_before.asked || now.refused != g_before.refused) {
            detail::Finish(RV::Outcome::Fail, "Right Alt pinged on a Left Alt key: %u asked and %u refused",
                           now.asked - g_before.asked, now.refused - g_before.refused);
            return false;
        }
        if (!PostAlt(false)) {
            detail::Finish(RV::Outcome::Invalid, "the game window was not found to post Left Alt to");
            return false;
        }
        Go(Step::AltLeft);
        return false;
    }
    case Step::AltLeft: {
        if (!Counted()) {
            Within("Left Alt was not handled");
            return false;
        }
        const ui::ping_key::Presses now = ui::ping_key::Seen();
        const uint32_t asked = now.asked - g_before.asked, refused = now.refused - g_before.refused;
        if (asked != 1 || refused != 0) {
            detail::Finish(RV::Outcome::Fail, "Left Alt on a Left Alt key: %u asked and %u refused, wanted 1 and 0", asked, refused);
            return false;
        }
        detail::g_lastAskMs = ::GetTickCount64();
        UE_LOGI("[PING-DRILL] client: Right Alt did nothing, Left Alt asked");
        Restore();
        Go(Step::Done);
        return true;
    }
    case Step::Done:
        return true;
    }
    return false;
}

void Restore() {
    if (g_raised) {
        g_raised = false;
        kArms[g_arm].lower();
    }
    if (g_watching) {
        g_watching = false;
        ui::host_tools::event_binds::WatchDrillPost(0);
    }
    WriteBack(g_voiceRow);
    WriteBack(g_pingRow);
    ui::window_filter::SetDrillForeground(false);
}

}  // namespace coop::dev::ping_drill::key
