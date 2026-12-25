// coop/dev/mod_settings_drill_pause.cpp -- the mod-settings drill's pause arm: in a gameplay world, the drill opens the pause menu as
// the player does, presses its Settings button with posted mouse messages, and says which ui_settings_C is shown and whether the
// sections were built and filled in it. See coop/dev/mod_settings_drill.h.

#include "mod_settings_drill_detail.h"

#include "coop/dev/posted_click.h"
#include "coop/player/players_registry.h"
#include "coop/session/rig_verdict.h"
#include "ui/join_cover.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/pause_menu_state.h"
#include "ui/native_pointer.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"

#include <windows.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace coop::dev::mod_settings_drill::detail::pause {
namespace {

namespace R  = ue_wrap::reflection;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;
namespace PC = coop::dev::posted_click;
namespace RV = coop::rig_verdict;
namespace MS = ui::mod_settings;
namespace calls = ui::mod_settings::calls;

constexpr const char* kVerdictTag = "mod-settings-pause";

// Every wait is bounded from the step's own start and ends INVALID naming what it waited for. The first one waits for the
// world, its player and the pause menu, which is a boot's worth.
constexpr uint64_t kBoundMs = 60000;
constexpr uint64_t kReadyBoundMs = 240000;

// The pause menu's Settings button and the switcher that holds its pages, as the Blueprint names them.
constexpr const wchar_t* kSettingsButton = L"button_Settings";
constexpr const wchar_t* kSwitcherMember = L"switcher_widgets";

enum class Step { WaitReady, WaitMenu, Settle, Down, Up, WaitShown, Hand, Done };

const char* StepWaits(Step s) {
    switch (s) {
    case Step::WaitReady: return "the world's player, the pause menu and the watches to be up (an arm's session milestone too)";
    case Step::WaitMenu:  return "the pause menu to open after the player's Escape event";
    case Step::Settle:    return "the pause menu's Settings button to be laid out and the posted pointer to be on it";
    case Step::Down:      return "the button-down message to be posted";
    case Step::Up:        return "the button to read pressed, and the button-up message to be posted";
    case Step::WaitShown: return "the settings screen to be shown by the pause menu and given the sections";
    case Step::Hand:      return "the arm the screen was handed to";
    case Step::Done:      return "nothing";
    }
    return "?";
}

// Game thread only: OnFrameTail is the pump's.
Step      g_step = Step::WaitReady;
uint64_t  g_stepMs = 0;
void (*g_arm)() = nullptr;    // the arm the screen is handed to once it stands, null for the pause arm alone
bool      g_ready = false;    // the arm's session milestone was said: hosting at the host, joined at a client
PC::Aim   g_aim;
ue_wrap::CachedObjRef g_menu;     // the pause menu, held once it is seen so its loss is told

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}

void Finish(RV::Outcome o, const char* what) {
    ui::native_pointer::Release();
    const char* word = o == RV::Outcome::Pass ? "PASS" : o == RV::Outcome::Fail ? "FAIL" : "INVALID";
    UE_LOGI("%s: VERDICT %s %s%s%s", kTag, kVerdictTag, word, what[0] ? " " : "", what);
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

// What the widget switcher shows now: the page widget it holds active, null when it cannot be asked.
void* ActiveWidget(void* switcher) {
    void* cls = R::FindClass(L"WidgetSwitcher");
    void* fn = cls ? R::FindFunction(cls, L"GetActiveWidget") : nullptr;
    if (!switcher || !fn) return nullptr;
    ue_wrap::ParamFrame f(fn);
    if (!f.valid() || !ue_wrap::Call(switcher, f)) return nullptr;
    return f.Get<void*>(L"ReturnValue");
}

// What the section answers about the screen that is shown: the instance, its outer, whose menu holds it, and whether another
// ui_menu_C (the main menu's) holds the same one. Every live menu is listed, so the answer can be read off the lines.
// One walk of the object array, once, at the verdict.
bool SameAsMainMenu(void* menu, void* shown) {
    bool same = false;
    const std::vector<void*> menus = R::FindObjectsByClass(L"ui_menu_C");
    for (void* m : menus) {
        const bool isPause = ue_wrap::ui_menu::IsPauseInstance(m);
        void* held = NS::DonorField(m, L"umg_settings");
        UE_LOGI("%s: pause: live ui_menu_C %p isPause=%d umg_settings=%p%s%s", kTag, m, isPause ? 1 : 0, held,
                m == menu ? " (this pause menu)" : "", held && held == shown ? " (the shown screen)" : "");
        if (!isPause && held && held == shown) same = true;
    }
    return same;
}

void Report(void* menu, void* shown, void* active) {
    void* outer = R::OuterOf(shown);
    const std::optional<bool> enabled = U::WidgetIsEnabled(shown);
    bool visible = false;
    const bool visibleRead = calls::GetBool(shown, L"Widget", L"IsVisible", visible);
    UE_LOGI("%s: pause: the shown screen %p is a %ls, outer %p (%ls %ls), held by the pause menu %p as umg_settings", kTag, shown,
            R::ClassNameOf(shown).c_str(), outer, outer ? R::ClassNameOf(outer).c_str() : L"none",
            outer ? R::ToString(R::NameOf(outer)).c_str() : L"", menu);
    UE_LOGI("%s: pause: the menu's switcher holds %p active (%ls); screen enabled=%s visible=%s; live ui_settings_C: %d", kTag,
            active, active ? R::ClassNameOf(active).c_str() : L"none",
            enabled ? (*enabled ? "yes" : "no") : "unread", visibleRead ? (visible ? "yes" : "no") : "unread",
            R::CountObjectsByClass(L"ui_settings_C"));
}

// The click was handled to its end and the settings screen does not stand. A click the button lost before the release is no
// answer about the screen; one it had is the mod's failure, whether the screen came without the sections or not at all.
void JudgeHandledClick(void* shown, void* active) {
    if (const char* lost = PC::LostClick()) {
        Finish(RV::Outcome::Invalid, lost);
        return;
    }
    FinishF(RV::Outcome::Fail, "a click on the Settings button was handled and the settings screen %p %s (page shown %ls, the "
            "Settings handler seen %u times, sections built %d)", shown,
            shown && active == shown ? "was shown without the sections" : "was not shown",
            active ? R::ClassNameOf(active).c_str() : L"none", MS::Seen().start, MS::Built() ? 1 : 0);
}

void Tick() {
    if (g_step == Step::Hand) {   // the arm keeps its own bounds
        g_arm();
        return;
    }
    if (g_step == Step::Done) return;
    if (g_stepMs == 0) g_stepMs = ::GetTickCount64();
    const uint64_t bound = g_step == Step::WaitReady ? kReadyBoundMs : kBoundMs;
    if (::GetTickCount64() - g_stepMs > bound) {
        FinishF(RV::Outcome::Invalid, "timed out waiting for %s (step %d, screen started %u times, built %d)", StepWaits(g_step),
                static_cast<int>(g_step), MS::Seen().start, MS::Built() ? 1 : 0);
        return;
    }
    if (g_step > Step::WaitReady && !g_menu.Get()) {
        FinishF(RV::Outcome::Invalid, "the pause menu was destroyed while waiting for %s", StepWaits(g_step));
        return;
    }

    switch (g_step) {
    case Step::WaitReady: {
        if (g_arm && !g_ready) return;   // the Escape would open the menu in a world that is still loading
        if (ui::join_cover::Up()) return;   // it still fades after `joined`, and takes the clicks
        if (!coop::players::Registry::Get().Local()) return;
        void* menu = ue_wrap::ui_menu::PauseMenu();
        if (!menu) return;
        const char* dead = "";
        const MS::WatchState w = MS::Watches(&dead);
        if (w == MS::WatchState::Pending) return;
        if (w == MS::WatchState::Dead) {
            FinishF(RV::Outcome::Invalid, "the watch on %s is dead", dead);
            return;
        }
        if (!SendEscape()) {
            Finish(RV::Outcome::Invalid, "the Escape event was not found on the local player");
            return;
        }
        g_menu.Set(menu);
        UE_LOGI("%s: pause: Escape sent; the pause menu %p holds umg_settings %p", kTag, menu,
                NS::DonorField(menu, L"umg_settings"));
        Go(Step::WaitMenu);
        return;
    }

    case Step::WaitMenu:
        if (!ui::pause_menu_state::IsPauseMenuOpen()) return;
        UE_LOGI("%s: pause: the pause menu is open", kTag);
        Go(Step::Settle);
        return;

    case Step::Settle: {
        void* button = NS::DonorField(g_menu.Get(), kSettingsButton);
        if (!button) return;
        if (R::ClassNameOf(button) != L"Button") {
            FinishF(RV::Outcome::Invalid, "the pause menu's %ls is a %ls, not a Button: the menu changed shape", kSettingsButton,
                    calls::Narrow(R::ClassNameOf(button)).c_str());
            return;
        }
        switch (PC::AimAtWidget(g_aim, button)) {
        case PC::Aimed::Wait:     return;
        case PC::Aimed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return;
        case PC::Aimed::Covered:  Finish(RV::Outcome::Invalid, PC::kCoveredText); return;
        case PC::Aimed::On: {
            const std::optional<bool> enabled = U::WidgetIsEnabled(button);
            UE_LOGI("%s: pause: Settings button %p enabled=%s, press at client pixel (%ld,%ld)", kTag, button,
                    enabled ? (*enabled ? "yes" : "no") : "unread", g_aim.x, g_aim.y);
            if (enabled && !*enabled) {
                Finish(RV::Outcome::Invalid, "the pause menu's Settings button is disabled, so a press cannot open the screen");
                return;
            }
            Go(Step::Down);
            return;
        }
        }
        return;
    }

    case Step::Down:
        switch (PC::PostDown(g_aim, NS::DonorField(g_menu.Get(), kSettingsButton))) {
        case PC::Pressed::Sent:     break;
        case PC::Pressed::Moved:    Go(Step::Settle); return;
        case PC::Pressed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return;
        }
        Go(Step::Up);  // the up is posted once the button reads pressed: a press Slate did not take is aimed and posted again
        return;

    case Step::Up:
        switch (PC::AwaitPress(g_aim, NS::DonorField(g_menu.Get(), kSettingsButton), "the pause menu's Settings button")) {
        case PC::Landing::Wait:   return;
        case PC::Landing::Lost:   Go(Step::Settle); return;
        case PC::Landing::GaveUp: Finish(RV::Outcome::Invalid, PC::kNeverPressedText); return;
        case PC::Landing::Landed: break;
        }
        if (!PC::PostUp(g_aim)) {
            Finish(RV::Outcome::Invalid, "the game window was not found to post to");
            return;
        }
        Go(Step::WaitShown);
        return;

    case Step::WaitShown: {
        void* menu = g_menu.Get();
        void* shown = NS::DonorField(menu, L"umg_settings");
        void* active = shown ? ActiveWidget(NS::DonorField(menu, kSwitcherMember)) : nullptr;
        const bool isShown = shown && active == shown;
        if (const char* failure = MS::BuildFailure()) {
            // The sections are only ever built in the screen the menu holds, so a failed build is on the shown screen.
            FinishF(isShown ? RV::Outcome::Fail : RV::Outcome::Invalid, "the ui_settings_C %p %s from the pause menu, and the "
                    "sections were not built: %s", shown, isShown ? "was shown" : "was not shown", failure);
            return;
        }
        if (!isShown || !MS::Built() || MS::Screen() != shown || MS::Seen().fill == 0) {
            if (PC::ClickHandled(g_aim)) JudgeHandledClick(shown, active);
            return;
        }
        if (g_arm) {
            MS::ShowPage(MS::Page::Ours);   // the arms read and press our rows
            UE_LOGI("%s: pause: the screen %p stands with the sections; the arm takes over", kTag, shown);
            Go(Step::Hand);
            return;
        }
        Report(menu, shown, active);
        const bool same = SameAsMainMenu(menu, shown);
        FinishF(RV::Outcome::Pass,
                "a ui_settings_C %p was shown from the pause menu %p (outer %p); the main menu's ui_menu_C holds the same "
                "one: %s; the sections were built and filled in it",
                shown, menu, R::OuterOf(shown), same ? "yes" : "no");
        return;
    }

    case Step::Done:
        return;
    }
}

}  // namespace

// The player's Escape event, which opens the pause menu unless the player is dreaming, asleep, out of bounds, dead or
// ragdolled (the route coop/dev/pause_quit_drill takes). The local player is the registry's: a puppet is a mainPlayer_C too.
bool Resume() {
    void* menu = ue_wrap::ui_menu::PauseMenu();
    void* fn = menu ? R::FindFunction(R::ClassOf(menu), L"resume") : nullptr;
    if (!fn) return false;
    const int32_t size = R::FunctionFrameSize(fn);
    std::vector<uint8_t> frame(size > 0 ? static_cast<size_t>(size) : 0, 0u);
    R::CallFunction(menu, fn, frame.empty() ? nullptr : frame.data());
    return true;
}

bool SendEscape() {
    void* player = coop::players::Registry::Get().Local();
    void* fn = player ? R::FindFunction(R::ClassOf(player), P::name::MainPlayerEscapeFn) : nullptr;
    if (!fn) return false;
    const int32_t size = R::FunctionFrameSize(fn);
    std::vector<uint8_t> frame(size > 0 ? static_cast<size_t>(size) : 0, 0u);
    R::CallFunction(player, fn, frame.empty() ? nullptr : frame.data());
    return true;
}

void OnMilestone(const char* milestone) {
    const std::string_view m(milestone);
    if (m == "hosting" || m == "joined") g_ready = true;
}

void OnFrameTail(void (*arm)()) {
    g_arm = arm;
    Tick();
}

void Reopen() {
    g_ready = false;
    g_menu.Reset();
    ui::native_pointer::Release();
    PC::Forget(g_aim);
    Go(Step::WaitReady);
}

}  // namespace coop::dev::mod_settings_drill::detail::pause
