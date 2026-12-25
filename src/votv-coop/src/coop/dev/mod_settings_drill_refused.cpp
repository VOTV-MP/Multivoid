// coop/dev/mod_settings_drill_refused.cpp -- the mod-settings drill's refused arm (mod_settings_drill=refused): what the page's
// foot says about a value a writer refuses. It opens Settings from the main menu, stages "zz" in the exact name colour and
// "99999" in the port, and presses Apply: the foot names both rows with what they take, in the table's order, both boxes show
// their old values and neither row moved. Then the page is left and shown again: the foot is the game's sentence about hovering
// a setting. Every step is judged on the screen's own events and the first wrong one ends it FAIL. Says
// `rig: SHOT settings-refused`. The red (mod_settings_drill_red=refused_silent): Apply leaves the foot alone. Run line
// (mp.py): `menudrill --config mod_settings_drill=refused --verdict-tag mod-settings-refused`.

#include "mod_settings_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/ui_menu.h"

#include <windows.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <string>

namespace coop::dev::mod_settings_drill::detail::refused {
namespace {

namespace NS    = ui::native_screen;
namespace RV    = coop::rig_verdict;
namespace MS    = ui::mod_settings;
namespace CF    = coop::config;
namespace CR    = coop::config_registry;
namespace calls = ui::mod_settings::calls;

constexpr const char* kVerdictTag = "mod-settings-refused";
constexpr uint64_t kBoundMs = 60000, kReadyBoundMs = 240000, kShotHoldMs = 2500;
constexpr const char* kBadColour = "zz";     // not a colour: the exact row refuses it
constexpr const char* kBadPort = "99999";    // past the port row's range
constexpr size_t kExactEntry = 1;            // of the name colour's two entries, the exact text

enum class Step { WaitReady, WaitOpen, WaitApply, Shot, Done };

Step         g_step = Step::WaitReady;
uint64_t     g_stepMs = 0;
void*        g_menu = nullptr;    // compared, never dereferenced past a change
MS::Counts   g_before;            // the events seen before a press
std::wstring g_hover;             // the foot as our page first showed it: the game's sentence about hovering a setting
std::string  g_colourBox, g_portBox;   // what the two boxes showed before
std::string  g_colour;                 // and what the two rows held
long         g_port = 0;

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}

void Finish(RV::Outcome o, const char* fmt, ...) {
    char what[600];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(what, sizeof(what), fmt, args);
    va_end(args);
    MS::DevRefusedSilent(false);
    const char* word = o == RV::Outcome::Pass ? "PASS" : o == RV::Outcome::Fail ? "FAIL" : "INVALID";
    UE_LOGI("%s: refused: VERDICT %s %s", kTag, word, what);
    RV::Say(kVerdictTag, o, "%s", what);
    Go(Step::Done);
}

bool Foot(std::wstring& out) {
    void* const screen = MS::Screen();
    void* const desc = screen ? NS::DonorField(screen, L"rtb_desc") : nullptr;
    out.clear();
    return desc && calls::GetText(desc, L"RichTextBlock", L"GetText", out);
}

// The foot on one line, for the log and the verdict.
std::string OneLine(const std::wstring& foot) {
    std::string s = coop::text::ToUtf8Exact(foot);
    for (char& c : s)
        if (c == '\n' || c == '\r') c = '|';
    return s;
}

// The two lines the foot must read, in the table's order: the name colour stands before the port.
std::wstring Expected() {
    char colour[384], range[192], port[384];
    l10n::Fmt(colour, sizeof(colour), l10n::T("%1$s was not changed: %2$s"), l10n::T("Name colour, exact (#RRGGBB)"),
              l10n::T("it takes a colour such as #FFA500"));
    l10n::Fmt(range, sizeof(range), l10n::T("it takes a whole number from %1$d to %2$d"), 1, 65535);
    l10n::Fmt(port, sizeof(port), l10n::T("%1$s was not changed: %2$s"), l10n::T("Port (UDP)"), range);
    const std::string both = std::string(colour) + "\n" + port;
    return coop::text::FromUtf8Lossy(both.data(), both.size());
}

// Once our page stands: the old values are noted, the two bad ones staged and Apply pressed.
void StageAndApply() {
    if (!Foot(g_hover) || g_hover.empty()) {
        Finish(RV::Outcome::Invalid, "the screen's foot reads nothing as our page opens");
        return;
    }
    const CR::Row* const colour = CR::rows::nick_color.row;
    const CR::Row* const port = CR::rows::net_port.row;
    if (!MS::WidgetValue(colour, g_colourBox, kExactEntry) || !MS::WidgetValue(port, g_portBox)) {
        Finish(RV::Outcome::Invalid, "the two boxes could not be read before the change");
        return;
    }
    g_colour = CF::ResolveString(CR::rows::nick_color);
    g_port = CF::ResolveInt(CR::rows::net_port);
    std::string staged, stagedPort;
    if (!MS::DevNameplatePick(colour, kBadColour, kExactEntry) || !MS::DevNameplatePick(port, kBadPort) ||
        !MS::Staged(colour, staged, kExactEntry) || staged != kBadColour || !MS::Staged(port, stagedPort) ||
        stagedPort != kBadPort) {
        Finish(RV::Outcome::Invalid, "the two bad values could not be staged");
        return;
    }
    g_before = MS::Seen();
    if (!MS::DevPressApply()) {
        Finish(RV::Outcome::Invalid, "the screen's Apply could not be pressed");
        return;
    }
    Go(Step::WaitApply);
}

void JudgeApply() {
    std::wstring foot;
    if (!Foot(foot)) {
        Finish(RV::Outcome::Invalid, "the screen's foot could not be read after Apply");
        return;
    }
    if (foot != Expected()) {
        Finish(RV::Outcome::Fail, "the foot does not name the refused row: it reads '%s'", OneLine(foot).c_str());
        return;
    }
    std::string colourBox, portBox;
    if (!MS::WidgetValue(CR::rows::nick_color.row, colourBox, kExactEntry) || !MS::WidgetValue(CR::rows::net_port.row, portBox)) {
        Finish(RV::Outcome::Invalid, "the two boxes could not be read after Apply");
        return;
    }
    if (colourBox != g_colourBox || portBox != g_portBox) {
        Finish(RV::Outcome::Fail, "a refused box does not show its old value: colour '%s' (was '%s'), port '%s' (was '%s')",
               colourBox.c_str(), g_colourBox.c_str(), portBox.c_str(), g_portBox.c_str());
        return;
    }
    if (CF::ResolveString(CR::rows::nick_color) != g_colour || CF::ResolveInt(CR::rows::net_port) != g_port) {
        Finish(RV::Outcome::Fail, "a refused value reached the config");
        return;
    }
    UE_LOGI("%s: refused: the foot reads '%s', both boxes and rows as they were", kTag, OneLine(foot).c_str());
    UE_LOGI("rig: SHOT settings-refused");
    Go(Step::Shot);
}

// The page left and shown again after the picture's hold: the foot is the game's sentence on both.
void SwapAndJudge() {
    if (::GetTickCount64() - g_stepMs < kShotHoldMs) return;
    for (const MS::Page page : {MS::Page::Game, MS::Page::Ours}) {
        std::wstring foot;
        if (!MS::ShowPage(page) || !Foot(foot)) {
            Finish(RV::Outcome::Invalid, "the page could not be swapped or the foot read");
            return;
        }
        if (foot != g_hover) {
            Finish(RV::Outcome::Fail, "the foot did not return to the game's sentence on %s page: it reads '%s'",
                   page == MS::Page::Game ? "the game's" : "our", OneLine(foot).c_str());
            return;
        }
    }
    Finish(RV::Outcome::Pass, "the foot names both refused rows with what they take, the boxes and rows are as they were, and "
                              "the game's sentence returns when the page changes");
}

void ReadyTick() {
    void* const menu = ue_wrap::ui_menu::GamemodeMenu();
    if (!menu || ue_wrap::ui_menu::IsPauseInstance(menu)) return;
    void* const settings = NS::DonorField(menu, L"umg_settings");
    if (!settings || ue_wrap::field_io::ArrayPropertyNum(settings, L"sliders") <= 0) return;
    const char* dead = "";
    const MS::WatchState w = MS::Watches(&dead);
    if (w == MS::WatchState::Pending) return;
    if (w == MS::WatchState::Dead) {
        Finish(RV::Outcome::Invalid, "the watch on %s is dead", dead);
        return;
    }
    MS::DevRefusedSilent(RedNow() == RedArm::RefusedSilent);
    g_menu = menu;
    g_before = MS::Seen();
    if (!MS::PressSettings(menu)) {
        Finish(RV::Outcome::Invalid, "the main menu's Settings could not be pressed");
        return;
    }
    Go(Step::WaitOpen);
}

// The screen has started and filled its rows; our page is shown if the press came before the sections stood.
void OpenTick() {
    if (!MS::Built() || MS::Seen().fill == g_before.fill) return;
    if (MS::PageShown() != MS::Page::Ours) {
        if (!MS::ShowPage(MS::Page::Ours)) Finish(RV::Outcome::Invalid, "our page could not be shown");
        return;
    }
    StageAndApply();
}

}  // namespace

void OnFrameTail() {
    if (g_step == Step::Done) return;
    if (g_stepMs == 0) g_stepMs = ::GetTickCount64();
    const uint64_t bound = g_step == Step::WaitReady ? kReadyBoundMs : kBoundMs;
    if (::GetTickCount64() - g_stepMs > bound) {
        Finish(RV::Outcome::Invalid, "timed out at step %d", static_cast<int>(g_step));
        return;
    }
    if (g_step != Step::WaitReady && ue_wrap::ui_menu::GamemodeMenu() != g_menu) {
        Finish(RV::Outcome::Invalid, "the menu was destroyed under the drill");
        return;
    }
    if (const char* failure = MS::BuildFailure()) {
        Finish(RV::Outcome::Fail, "the sections or their page were not built: %s", failure);
        return;
    }
    switch (g_step) {
    case Step::WaitReady: ReadyTick(); return;
    case Step::WaitOpen:  OpenTick(); return;
    case Step::WaitApply:
        if (MS::Seen().apply != g_before.apply) JudgeApply();
        return;
    case Step::Shot:      SwapAndJudge(); return;
    case Step::Done:      return;
    }
}

}  // namespace coop::dev::mod_settings_drill::detail::refused
