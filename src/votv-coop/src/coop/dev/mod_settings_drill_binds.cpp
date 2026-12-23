// coop/dev/mod_settings_drill_binds.cpp -- the mod-settings drill's binds arm: in the main menu, the drill presses Settings and the
// settings screen's Binds button with posted mouse messages, gives the push-to-talk row of the mod's keys a key and presses its
// reset, gives the ping's row push to talk's key (refused) and a free one (taken) and resets it, then presses the game's own
// Reset and the Binds screen's Back, and says whether the game's input mappings stayed as they were and the script-gate hold
// of the screen was given back. The pause flavour (mod_settings_drill=binds_pause) runs the same legs from the
// pause menu of a gameplay world, which the player's Escape event opens, and ends on Back, Binds again and a posted Escape: the
// game's Back leaves the menu's widgetEnter null, so that Escape reaches the menu's own resume and closes the pause menu with the
// switcher still on the Binds page. Run lines (mp.py), config keys as the ini's: the main flavour is `menudrill --config
// mod_settings_drill=binds --config drill_cursor=1 --verdict-tag mod-settings-binds`; the pause flavour is `smoke --host-fresh
// --host-config mod_settings_drill=binds_pause,drill_cursor=1 --done-marker "rig: VERDICT mod-settings-binds PASS" --fail-marker
// "rig: VERDICT mod-settings-binds FAIL"`, and its red adds mod_settings_drill_red=escape and must end FAIL "the hold leaked past
// Escape". The ping row's red is `menudrill --config mod_settings_drill=binds --config drill_cursor=1 --config
// mod_settings_drill_red=owned --verdict-tag mod-settings-binds` and must end FAIL "the config holds 'G' for ping.key". See
// coop/dev/mod_settings_drill.h.

#include "mod_settings_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/game_window.h"
#include "coop/dev/posted_click.h"
#include "coop/player/players_registry.h"
#include "coop/session/rig_verdict.h"
#include "coop/voice/voice_chat.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/pause_menu_state.h"
#include "ui/native_pointer.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/input_settings.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"

#include <windows.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

namespace coop::dev::mod_settings_drill::detail::binds {
namespace {

namespace R  = ue_wrap::reflection;
namespace U  = ue_wrap::umg;
namespace IS = ue_wrap::input_settings;
namespace NS = ui::native_screen;
namespace PC = coop::dev::posted_click;
namespace RV = coop::rig_verdict;
namespace MS = ui::mod_settings;
namespace CR = coop::config_registry;
namespace CF = coop::config;
namespace GW = coop::dev::game_window;
namespace calls = ui::mod_settings::calls;

constexpr const char* kVerdictTag = "mod-settings-binds";

// Every wait is bounded from the step's own start and ends INVALID naming what it waited for. The first one waits for the main
// menu, which is a boot's worth.
constexpr uint64_t kBoundMs = 60000;
constexpr uint64_t kReadyBoundMs = 240000;

// The members the Blueprints name the buttons by, and the game's own Reset handler (the screen's, by name: the red arm puts the
// game's key arrays back with it).
constexpr const wchar_t* kSettingsButton = L"button_Settings";
constexpr const wchar_t* kBindsButton = L"button_binds";
constexpr const wchar_t* kResetButton = L"button_reset";
constexpr const wchar_t* kBackButton = L"button_exit";
constexpr const wchar_t* kGameResetHandler =
    L"BndEvt__ui_keybinds_button_reset_K2Node_ComponentBoundEvent_1_OnButtonClickedEvent__DelegateSignature";

// What the drill presses, in this order.
enum class Press { Settings, Binds, Ptt, PttReset, PingOwned, Ping, PingReset, GameReset, Back, SettingsBack };

enum class Step { WaitReady, WaitMenu, Aim, Hold, Down, Up, Effect, WaitArmed, WaitKey, WaitEscape, Done };

// The frames given to the hold's release after the page left the Binds screen.
constexpr int kSettleTicks = 3;

// How long the game's Reset button is held still for its picture.
constexpr uint64_t kShotHoldMs = 3000;

// The flavour the arm runs in, given with the first frame tail: from the pause menu of a gameplay world, or from the main menu.
bool g_pause = false;

const char* PressName(Press p) {
    switch (p) {
    case Press::Settings:  return "the main menu's Settings button";
    case Press::Binds:     return "the settings screen's Binds button";
    case Press::Ptt:       return "the push-to-talk row's key button";
    case Press::PttReset:  return "the push-to-talk row's reset button";
    case Press::PingOwned:
    case Press::Ping:      return "the ping row's key button";
    case Press::PingReset: return "the ping row's reset button";
    case Press::GameReset: return "the game's own Reset button";
    case Press::Back:      return "the Binds screen's Back button";
    case Press::SettingsBack: return "the settings screen's Back button";
    }
    return "?";
}

const char* StepWaits(Step s, Press p) {
    switch (s) {
    case Step::WaitReady: return g_pause ? "the world's player, the pause menu, its settings and Binds screens and the watches to be up"
                                         : "the main menu, its settings and Binds screens and the watches to be up";
    case Step::WaitMenu:  return "the pause menu to open after the player's Escape event";
    case Step::Aim:      return "the button to be laid out inside its view and the posted pointer to be on it";
    case Step::Hold:      return "the picture of the button to be held";
    case Step::Down:      return "the button-down message to be posted";
    case Step::Up:        return "the button to read pressed, and the button-up message to be posted";
    case Step::WaitArmed: return "the screen to hold the push-to-talk row as the row waiting for a key";
    case Step::WaitKey:   return "the game's setBind to run on the posted key and the mod to take it";
    case Step::WaitEscape: return g_pause ? "the pause menu to close after the posted Escape"
                                          : "the menu's switcher to leave the Binds screen after the posted Escape";
    case Step::Done:      return "nothing";
    case Step::Effect:
        switch (p) {
        case Press::Settings:  return "the settings screen to be shown and given the sections";
        case Press::Binds:     return "the Binds screen to open, take the hold and list the key rows";
        case Press::Ptt:       return "the row to be armed";
        case Press::PttReset:  return "the row's reset to be taken by the mod";
        case Press::PingOwned:
        case Press::Ping:      return "the ping row to be armed";
        case Press::PingReset: return "the ping row's reset to be taken by the mod";
        case Press::GameReset: return "the game's gen() to rebuild the list";
        case Press::Back:      return "the Binds screen's Back handler to fire";
        case Press::SettingsBack: return "the menu's switcher to show the main menu page";
        }
    }
    return "?";
}

// The mod's keys, as the config held them: written back before the verdict, so the install is as the drill found it.
struct KeyRow {
    const CR::StringRow* row;
    std::string          token;
};
KeyRow g_keys[] = {{&CR::rows::voice_ptt_key, {}}, {&CR::rows::voice_radio_ptt_key, {}}, {&CR::rows::voice_whisper_key, {}},
                   {&CR::rows::voice_mute_key, {}}, {&CR::rows::ping_key, {}},
                   // The game's Reset, which the drill presses, puts these to their defaults too.
                   {&CR::rows::chat_key, {}}, {&CR::rows::ui_menu_key, {}}, {&CR::rows::cheats_menu_key, {}},
                   {&CR::rows::cheats_camera_key, {}}, {&CR::rows::ui_screenshot_key, {}}};

// Game thread only: OnFrameTail is the pump's.
Step      g_step = Step::WaitReady;
Press     g_press = Press::Settings;
uint64_t  g_stepMs = 0;
uint64_t  g_holdUntil = 0;
PC::Aim   g_aim;
bool      g_scrolled = false;      // this press's scroll request was made
bool      g_classChecked = false;  // this press's button was checked to be a Button
void*     g_target = nullptr;      // the button of this press
bool      g_escapeLeg = false;     // the last leg: Binds opened again and left by Escape
int       g_settleTicks = 0;
unsigned  g_vk = 'K';              // the key given to the push-to-talk row
std::string g_want = "K";          // its token
unsigned  g_pingVk = 'J';          // the free key given to the ping's row
std::string g_pingWant = "J";      // its token
std::string g_pingBefore;          // what the ping's row held before the key it must refuse
MS::BindsCounts g_before;          // the events seen when the press was posted
uint32_t  g_fillBefore = 0;        // the settings screen's fills when the press was posted: Settings opened again is a new one
std::vector<IS::KeyUse> g_maps;    // the game's input mappings before the first capture
ue_wrap::CachedObjRef g_menu;

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}

std::wstring Wide(const std::string& s) { return std::wstring(s.begin(), s.end()); }

bool SameMappings(const std::vector<IS::KeyUse>& a, const std::vector<IS::KeyUse>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (a[i].action != b[i].action || a[i].key != b[i].key || a[i].shift != b[i].shift || a[i].ctrl != b[i].ctrl ||
            a[i].alt != b[i].alt || a[i].axis != b[i].axis)
            return false;
    return true;
}

// What the red arm leaves behind is the game's own key arrays, written by its setBind on our row: the game's Reset puts them to its
// defaults, as the green arm's own step does.
void PutGameKeysBack() {
    void* screen = MS::BindsScreen();
    void* fn = screen ? R::FindFunction(R::ClassOf(screen), kGameResetHandler) : nullptr;
    ue_wrap::ParamFrame f(fn);
    if (!fn || !f.valid() || !ue_wrap::Call(screen, f)) UE_LOGW("%s: binds: the game's Reset handler could not be called to put its keys back", kTag);
}

// The verdict, said at once and once, with the install as the drill found it.
void Finish(RV::Outcome o, const char* what) {
    ui::native_pointer::Release();
    escape::End();
    // A verdict decided before the screen was left leaves no hold taken.
    MS::DevBindsRelease("the drill ended");
    if (RedNow() == RedArm::Binds && MS::BindsSeen().captures > 0) PutGameKeysBack();
    MS::DevBindsNoCancel(false);
    MS::DevBindsNoEscapeRelease(false);
    MS::DevBindsNoOwnedRefusal(false);
    for (const KeyRow& k : g_keys) {
        if (k.token == (k.row->row->defS ? k.row->row->defS : "")) CF::ResetValue(*k.row);
        else CF::SetValue(*k.row, k.token.c_str());
    }
    const char* word = o == RV::Outcome::Pass ? "PASS" : o == RV::Outcome::Fail ? "FAIL" : "INVALID";
    UE_LOGI("%s: binds: VERDICT %s %s%s%s", kTag, kVerdictTag, word, what[0] ? " " : "", what);
    RV::Say(kVerdictTag, o, "%s", what);
    Go(Step::Done);
}

void FinishF(RV::Outcome o, const char* fmt, ...) {
    char buf[384];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    Finish(o, buf);
}

// The button a press aims at, null while it is not there to be read.
void* TargetOf(Press p) {
    void* menu = g_menu.Get();
    switch (p) {
    case Press::Settings:  return NS::DonorField(menu, kSettingsButton);
    case Press::Binds:     return NS::DonorField(MS::Screen(), kBindsButton);
    case Press::Ptt:       return MS::BindsButton(CR::rows::voice_ptt_key.row);
    case Press::PttReset:  return MS::BindsResetButton(CR::rows::voice_ptt_key.row);
    case Press::PingOwned:
    case Press::Ping:      return MS::BindsButton(CR::rows::ping_key.row);
    case Press::PingReset: return MS::BindsResetButton(CR::rows::ping_key.row);
    case Press::GameReset: return NS::DonorField(MS::BindsScreen(), kResetButton);
    case Press::Back:      return NS::DonorField(MS::BindsScreen(), kBackButton);
    case Press::SettingsBack: return NS::DonorField(MS::Screen(), kBackButton);
    }
    return nullptr;
}

void Next(Press p) {
    g_press = p;
    g_scrolled = false;
    g_classChecked = false;
    g_target = nullptr;
    PC::Forget(g_aim);
    Go(Step::Aim);
}

// Where the game's Reset button is before its press: its owner, rect, live visibility and enabled state, the window's client size
// and the visibility chain to the root, then the SHOT line the runner's picture is taken on.
void SayPlace(void* button, const RECT& client) {
    ue_wrap::FVector2D tl{}, sz{};
    U::WidgetScreenRect(button, tl, sz);
    const std::optional<uint8_t> vis = U::WidgetVisibility(button);
    const std::optional<bool> enabled = U::WidgetIsEnabled(button);
    void* const screen = MS::BindsScreen();
    UE_LOGI("%s: binds: the game's Reset button %p, read off the %ls %p: rect (%.0f,%.0f) %.0fx%.0f, client %ldx%ld, "
            "visibility %d, enabled=%s",
            kTag, button, R::ClassNameOf(screen).c_str(), screen, double(tl.X), double(tl.Y), double(sz.X), double(sz.Y),
            client.right - client.left, client.bottom - client.top, vis ? static_cast<int>(*vis) : -1,
            enabled ? (*enabled ? "yes" : "no") : "unread");
    U::LogVisibilityChain(kTag, button);
    UE_LOGI("rig: SHOT binds-reset");
}

// What a key or a reset has left on `row`, judged at once, the game's mappings first: a body of the game's own that ran on our
// row is the failure the refusal exists to prevent, whatever else the row shows. Then the config holds `want` and the row shows
// it, and the drill goes on to `next`.
void JudgeRow(const CR::StringRow& row, const std::string& want, const char* after, Press next) {
    std::vector<IS::KeyUse> now;
    if (!IS::ReadMappings(now)) {
        FinishF(RV::Outcome::Invalid, "the game's input mappings could not be read after %s", after);
        return;
    }
    if (!SameMappings(g_maps, now)) {
        FinishF(RV::Outcome::Fail, "the game's input mappings changed after %s (%zu rows before, %zu after)", after, g_maps.size(),
                now.size());
        return;
    }
    const std::string held = CF::ResolveString(row);
    if (held != want) {
        FinishF(RV::Outcome::Fail, "the config holds '%s' for %s after %s, wanted '%s'", held.c_str(), row.row->key, after,
                want.c_str());
        return;
    }
    std::wstring shown;
    if (!MS::BindsShownKey(row.row, shown) || shown != Wide(want)) {
        FinishF(RV::Outcome::Fail, "the row of %s shows '%ls' after %s, wanted '%s'", row.row->key, shown.c_str(), after,
                want.c_str());
        return;
    }
    UE_LOGI("%s: binds: after %s: config '%s', row '%ls', the game's %zu mappings unchanged", kTag, after, held.c_str(),
            shown.c_str(), now.size());
    Next(next);
}

std::string DefaultOf(const CR::StringRow& row) { return row.row->defS ? row.row->defS : ""; }

// The key event of an armed row, by the press that armed it.
void JudgeKey() {
    switch (g_press) {
    case Press::PingOwned:
        JudgeRow(CR::rows::ping_key, g_pingBefore, "push to talk's key was given to the ping's row", Press::Ping);
        return;
    case Press::Ping:
        JudgeRow(CR::rows::ping_key, g_pingWant, "a free key was given to the ping's row", Press::PingReset);
        return;
    default:
        JudgeRow(CR::rows::voice_ptt_key, g_want, "a key was given to the push-to-talk row", Press::PttReset);
        return;
    }
}

// What a press has led to, read each tick; Wait until it has.
void Effect() {
    const MS::BindsCounts seen = MS::BindsSeen();
    switch (g_press) {
    case Press::Settings:
        if (const char* failure = MS::BuildFailure()) {
            Finish(RV::Outcome::Invalid, failure);
            return;
        }
        if (!MS::Built() || MS::Seen().fill <= g_fillBefore) return;
        Next(Press::Binds);
        return;

    case Press::Binds:
        if (const char* failure = MS::BindsFailure()) {
            FinishF(RV::Outcome::Fail, "the Binds screen was opened and the key rows were not built: %s", failure);
            return;
        }
        if (seen.opened <= g_before.opened || !MS::BindsListed()) return;
        if (seen.holds <= g_before.holds || !MS::BindsHeld()) {
            Finish(RV::Outcome::Fail, "the Binds screen listed the key rows and the script-gate hold was not taken");
            return;
        }
        if (!IS::ReadMappings(g_maps)) {
            Finish(RV::Outcome::Invalid, "the game's input mappings could not be read before the key");
            return;
        }
        UE_LOGI("%s: binds: the Binds screen %p lists the key rows, the hold is taken; the game holds %zu input mappings", kTag,
                MS::BindsScreen(), g_maps.size());
        if (!g_escapeLeg) {
            Next(Press::Ptt);
            return;
        }
        // The last leg: the screen is left by the game's own Escape, which runs no Back handler, and the hold must still go.
        if (escape::Arm() == Pace::Wait) return;
        if (!MS::BindsShown()) {
            Finish(RV::Outcome::Invalid, "the Binds screen is not the page the menu's switcher shows, so Escape cannot be judged");
            return;
        }
        {
            // Where Slate would route the key: the widget holding keyboard focus gets OnKeyDown first, and the game's
            // ui_keybinds_C::OnKeyDown takes every key as a bind, so a focused Binds screen
            // swallows Escape before ui_menu_C::OnKeyDown sees it. -1 = the read failed.
            void* const menu = ue_wrap::ui_menu::GamemodeMenu();
            auto focus = [](void* w) {
                bool v = false;
                return w && calls::GetBool(w, L"Widget", L"HasKeyboardFocus", v) ? int(v) : -1;
            };
            const HWND win = GW::GameWindow();
            UE_LOGI("%s: binds: before Escape: foreground=%s, keyboard focus: ui_menu %d, ui_settings %d, ui_keybinds %d",
                    kTag, win && GetForegroundWindow() == win ? "the game" : "another window", focus(menu),
                    focus(menu ? NS::DonorField(menu, L"umg_settings") : nullptr), focus(MS::BindsScreen()));
        }
        escape::Begin();
        if (!GW::PostKeyPress(VK_ESCAPE)) {
            Finish(RV::Outcome::Invalid, "the game window was not found to post Escape to");
            return;
        }
        UE_LOGI("%s: binds: Escape was posted on the Binds screen", kTag);
        g_before = MS::BindsSeen();
        g_settleTicks = 0;
        Go(Step::WaitEscape);
        return;

    case Press::Ptt:
    case Press::PingOwned:
    case Press::Ping:
        Go(Step::WaitArmed);
        return;

    case Press::PttReset:
        if (seen.resets <= g_before.resets) return;
        g_pingBefore = CF::ResolveString(CR::rows::ping_key);
        JudgeRow(CR::rows::voice_ptt_key, DefaultOf(CR::rows::voice_ptt_key), "the push-to-talk row's reset", Press::PingOwned);
        return;

    case Press::PingReset:
        if (seen.resets <= g_before.resets) return;
        JudgeRow(CR::rows::ping_key, DefaultOf(CR::rows::ping_key), "the ping row's reset", Press::GameReset);
        return;
    case Press::GameReset:
        if (seen.gens <= g_before.gens) return;
        if (!MS::BindsListed()) {
            Finish(RV::Outcome::Fail, "the game's own Reset rebuilt its list and the key rows are not in it");
            return;
        }
        UE_LOGI("%s: binds: the game's own Reset rebuilt the list and the key rows are listed again", kTag);
        Next(Press::Back);
        return;

    case Press::Back:
        if (seen.exits <= g_before.exits) return;
        if (MS::BindsHeld() || seen.releases <= g_before.releases) {
            Finish(RV::Outcome::Fail, "the Binds screen's Back was pressed and the script-gate hold was not given back");
            return;
        }
        // Back is proven. The game's Back from Binds writes the menu's widgetEnter from ui_keybinds' own `settings` member, which no
        // asset sets, so it leaves widgetEnter null and the game's Escape has nowhere to return to but the menu's own resume (the
        // escape probe's line shows it: ui_menu_C::OnKeyDown with widgetEnter=0). The pause flavour judges that route: Binds is
        // pressed again at once and Escape closes the pause menu. The main flavour judges the Escape of an entry made from the
        // menu, where the settings screen's resume answers: Settings is left by its own Back and opened again, then Binds.
        // The probe's watches are asked for now.
        g_escapeLeg = true;
        escape::Arm();
        Next(g_pause ? Press::Binds : Press::SettingsBack);
        return;

    case Press::SettingsBack: {
        const std::optional<int32_t> page = escape::ActiveIndex(g_menu.Get());
        if (!page || *page != 0) return;
        UE_LOGI("%s: binds: the settings screen's Back showed the main menu page; Settings is opened again from the menu's button", kTag);
        Next(Press::Settings);
        return;
    }
    }
}

// The Escape's handler has moved the page off the Binds screen, or closed the pause menu, and the frames after it have passed: the
// hold is given back or it leaked. The leak is decided first.
void JudgeEscape() {
    const MS::BindsCounts seen = MS::BindsSeen();
    if (MS::BindsHeld()) {
        FinishF(RV::Outcome::Fail, "the hold leaked past Escape: the Binds screen is no longer on screen, the hold is still taken (a "
                "resume of the game's menu ran %u times, the hold was given back %u times since the key)",
                seen.resumes - g_before.resumes, seen.releases - g_before.releases);
        return;
    }
    if (seen.resumes <= g_before.resumes) {
        Finish(RV::Outcome::Fail, "the hold was given back after Escape, but not by a resume of the game's menu");
        return;
    }
    if (g_pause) UE_LOGI("%s: binds: the pause menu closed and the hold was given back by the menu's resume", kTag);
    Finish(RV::Outcome::Pass,
           "the key rows were listed in the game's Binds screen under the script-gate hold; a key given to the push-to-talk "
           "row reached the config and the row and left the game's input mappings as they were; the row's reset took it back to "
           "its default; the ping's row refused push to talk's key, took a free one and was reset; the game's own Reset left the "
           "rows listed; Back and Escape each gave the hold back");
}

void Tick() {
    if (g_step == Step::Done) return;
    if (g_stepMs == 0) g_stepMs = ::GetTickCount64();
    const uint64_t bound = g_step == Step::WaitReady ? kReadyBoundMs : kBoundMs;
    if (::GetTickCount64() - g_stepMs > bound) {
        // The game's Reset is told apart on the line: a press that never reached its button, or a gen() the watch did not see.
        const MS::BindsCounts seen = MS::BindsSeen();
        char extra[220] = "";
        if (g_press == Press::GameReset) {
            // The screen's click-catching overlay (shown while a row waits for a key) would take the press before the button.
            const std::optional<uint8_t> overlay = U::WidgetVisibility(NS::DonorField(MS::BindsScreen(), L"img_overlay"));
            std::snprintf(extra, sizeof(extra),
                          "; the game's Reset handler fired %u times since the press, the gen watch is %s, gen ran %u times, the "
                          "overlay's visibility is %d",
                          seen.gameResets - g_before.gameResets, MS::BindsGenWatchLive() ? "live" : "NOT live",
                          seen.gens - g_before.gens, overlay ? static_cast<int>(*overlay) : -1);
        }
        FinishF(RV::Outcome::Invalid, "timed out waiting for %s (step %d, press %s)%s", StepWaits(g_step, g_press),
                static_cast<int>(g_step), PressName(g_press), extra);
        return;
    }

    switch (g_step) {
    case Step::WaitReady: {
        // The pause menu is the gamemode's once a world stands with its player; the main menu is the one in the menu level.
        if (g_pause && !coop::players::Registry::Get().Local()) return;
        void* menu = g_pause ? ue_wrap::ui_menu::PauseMenu() : ue_wrap::ui_menu::GamemodeMenu();
        if (!menu || (!g_pause && ue_wrap::ui_menu::IsPauseInstance(menu))) return;
        if (!NS::DonorField(menu, L"umg_settings") || !NS::DonorField(menu, L"umg_keybinds")) return;
        const char* dead = "";
        const MS::WatchState w = MS::Watches(&dead);
        if (w == MS::WatchState::Pending) return;
        if (w == MS::WatchState::Dead) {
            FinishF(RV::Outcome::Invalid, "the watch on %s is dead", dead);
            return;
        }
        for (KeyRow& k : g_keys) k.token = CF::ResolveString(*k.row);
        if (g_keys[0].token == "K") {
            g_vk = 'L';
            g_want = "L";
        }
        if (g_keys[4].token == g_pingWant) {
            g_pingVk = 'N';
            g_pingWant = "N";
        }
        std::vector<IS::KeyUse> probe;
        if (!IS::ReadMappings(probe)) {
            Finish(RV::Outcome::Invalid, "the game's input mappings cannot be read");
            return;
        }
        g_menu.Set(menu);
        if (RedNow() == RedArm::Binds) MS::DevBindsNoCancel(true);
        if (RedNow() == RedArm::Escape) MS::DevBindsNoEscapeRelease(true);
        if (RedNow() == RedArm::Owned) MS::DevBindsNoOwnedRefusal(true);
        g_before = MS::BindsSeen();
        if (g_pause) {
            if (!pause::SendEscape()) {
                Finish(RV::Outcome::Invalid, "the Escape event was not found on the local player");
                return;
            }
            UE_LOGI("%s: binds: Escape sent; the pause menu %p holds umg_settings %p and umg_keybinds %p", kTag, menu,
                    NS::DonorField(menu, L"umg_settings"), NS::DonorField(menu, L"umg_keybinds"));
            Go(Step::WaitMenu);
            return;
        }
        Next(Press::Settings);
        return;
    }

    case Step::WaitMenu:
        if (!g_menu.Get()) {
            Finish(RV::Outcome::Invalid, "the pause menu was destroyed while waiting for it to open");
            return;
        }
        if (!ui::pause_menu_state::IsPauseMenuOpen()) return;
        UE_LOGI("%s: binds: the pause menu is open", kTag);
        Next(Press::Settings);
        return;

    case Step::Aim: {
        void* w = TargetOf(g_press);
        if (!w) return;
        if (!g_classChecked) {
            if (R::ClassNameOf(w) != L"Button") {
                FinishF(RV::Outcome::Invalid, "%s is a %ls, not a Button: the screen changed shape", PressName(g_press),
                        R::ClassNameOf(w).c_str());
                return;
            }
            g_classChecked = true;
        }
        if (g_press >= Press::Ptt && g_press <= Press::PingReset) {   // the rows of ours
            const char* why = "";
            const Pace pace = scroll::ToTop(MS::BindsScroll(), w, g_scrolled, PressName(g_press), why);
            if (pace == Pace::Invalid) Finish(RV::Outcome::Invalid, why);
            if (pace != Pace::Done) return;
        }
        switch (PC::AimAtWidget(g_aim, w)) {
        case PC::Aimed::Wait:     return;
        case PC::Aimed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return;
        case PC::Aimed::Covered:  Finish(RV::Outcome::Invalid, PC::kCoveredText); return;
        case PC::Aimed::On: {
            const std::optional<bool> enabled = U::WidgetIsEnabled(w);
            UE_LOGI("%s: binds: %s = %p enabled=%s, press at client pixel (%ld,%ld)", kTag, PressName(g_press), w,
                    enabled ? (*enabled ? "yes" : "no") : "unread", g_aim.x, g_aim.y);
            if (enabled && !*enabled) {
                FinishF(RV::Outcome::Invalid, "%s is disabled, so a press cannot fire its handler", PressName(g_press));
                return;
            }
            // A point outside the window's client area is not on the layout a player sees: nothing pressed there is this button.
            RECT client{};
            HWND win = GW::GameWindow();
            if (!win || !::GetClientRect(win, &client) || g_aim.x < client.left || g_aim.x >= client.right || g_aim.y < client.top ||
                g_aim.y >= client.bottom) {
                FinishF(RV::Outcome::Invalid, "the press point (%ld,%ld) of %s is outside the game window's client area", g_aim.x,
                        g_aim.y, PressName(g_press));
                return;
            }
            g_target = w;
            g_before = MS::BindsSeen();
            g_fillBefore = MS::Seen().fill;
            if (g_press == Press::GameReset) {
                SayPlace(w, client);
                g_holdUntil = ::GetTickCount64() + kShotHoldMs;
                Go(Step::Hold);
                return;
            }
            Go(Step::Down);
            return;
        }
        }
        return;
    }

    case Step::Hold:
        // The picture is taken on the SHOT line; the hold decides no verdict.
        if (::GetTickCount64() < g_holdUntil) return;
        Go(Step::Down);
        return;

    case Step::Down:
        switch (PC::PostDown(g_aim, g_target)) {
        case PC::Pressed::Sent:     break;
        case PC::Pressed::Moved:    Go(Step::Aim); return;  // the button moved since the aim settled: aim again
        case PC::Pressed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return;
        }
        Go(Step::Up);  // the up is posted once the button reads pressed: a press Slate did not take is aimed and posted again
        return;

    case Step::Up:
        switch (PC::AwaitPress(g_aim, g_target, PressName(g_press))) {
        case PC::Landing::Wait:   return;
        case PC::Landing::Lost:   Go(Step::Aim); return;
        case PC::Landing::GaveUp: Finish(RV::Outcome::Invalid, PC::kNeverPressedText); return;
        case PC::Landing::Landed: break;
        }
        if (!PC::PostUp(g_aim)) {
            Finish(RV::Outcome::Invalid, "the game window was not found to post to");
            return;
        }
        Go(Step::Effect);
        return;

    case Step::Effect:
        Effect();
        return;

    case Step::WaitArmed: {
        // The game's own handler of the row's button names the row the screen waits on: the key goes to it.
        void* active = NS::DonorField(MS::BindsScreen(), L"activeBind");
        if (!active || NS::DonorField(active, L"button_bind") != g_target) return;
        const unsigned vk = g_press == Press::PingOwned ? static_cast<unsigned>(coop::voice_chat::PttKey())
                            : g_press == Press::Ping ? g_pingVk
                                                     : g_vk;
        if (!GW::PostKeyPress(vk)) {
            Finish(RV::Outcome::Invalid, "the game window was not found to post the key to");
            return;
        }
        UE_LOGI("%s: binds: %s armed its row; the key 0x%02X was posted", kTag, PressName(g_press), vk);
        g_before = MS::BindsSeen();
        Go(Step::WaitKey);
        return;
    }

    case Step::WaitKey:
        if (MS::BindsSeen().captures <= g_before.captures) return;
        JudgeKey();
        return;

    case Step::WaitEscape:
        // The page leaving the Binds screen (the pause menu closing, in the pause flavour: its page stays) is the Escape's own handler
        // having run, seen with no help of ours; a few frames settle it.
        if ((g_pause ? ui::pause_menu_state::IsPauseMenuOpen() : MS::BindsShown()) || ++g_settleTicks < kSettleTicks) return;
        JudgeEscape();
        return;

    case Step::Done:
        return;
    }
}

}  // namespace

void OnFrameTail(bool fromPauseMenu) {
    g_pause = fromPauseMenu;
    Tick();
}

}  // namespace coop::dev::mod_settings_drill::detail::binds
