// coop/dev/mod_settings_drill_page.cpp -- the mod-settings drill's page arm (mod_settings_drill=page): our page of Settings by
// the cursor alone. It presses the main menu's Settings (the game's list shown, ours not; our button clear of the lucky one),
// the page button (ours shown, the button's word changed), one of our check boxes (staged), the page button back and again (the
// staged value held), Hide all (ours folded), the search box (typed: our rows filter), the page button twice (the filter held),
// the search box again (rubbed out: the rows return), Back and Settings once more (the game's page). Each press is judged when
// it has been handled, and the first wrong one ends it FAIL. Says `rig: SHOT settings-page-game` and `settings-page-ours`. The
// red (mod_settings_drill_red=page_stays): a press of the page button changes nothing. Run line (mp.py):
// `menudrill --config mod_settings_drill=page --config drill_cursor=1 --verdict-tag mod-settings-page`.

#include "mod_settings_drill_detail.h"

#include "coop/config/config_registry.h"
#include "coop/dev/drill_cursor.h"
#include "coop/dev/game_window.h"
#include "coop/dev/posted_click.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/native_pointer.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"

#include <windows.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>

namespace coop::dev::mod_settings_drill::detail::page_arm {
namespace {

namespace U     = ue_wrap::umg;
namespace NS    = ui::native_screen;
namespace PC    = coop::dev::posted_click;
namespace GW    = coop::dev::game_window;
namespace RV    = coop::rig_verdict;
namespace MS    = ui::mod_settings;
namespace CR    = coop::config_registry;
namespace calls = ui::mod_settings::calls;

constexpr const char* kVerdictTag = "mod-settings-page";
constexpr uint64_t kBoundMs = 60000, kReadyBoundMs = 240000, kShotHoldMs = 2500;
constexpr uint8_t kCollapsed = 1, kHidden = 2;   // ESlateVisibility

enum class Press { Open, ToOurs, Check, ToGame, ToOursAgain, HideAll, Search, SwapOut, SwapBack, SearchAgain, Back, Reopen };
// A laid-out edge may reach this far into its neighbour and still be beside it (whole-pixel rounding).
constexpr float kEdgePx = 1.f;
enum class Step { WaitReady, Aim, Down, Up, Released, Shot, Typing, Rubbing, Done };

Step                  g_step = Step::WaitReady;
Press                 g_press = Press::Open;
uint64_t              g_stepMs = 0;
ue_wrap::CachedObjRef g_menu;
PC::Aim               g_aim;
MS::Counts            g_before;           // the events seen when a press was posted
bool                  g_scrolled = false;
std::string           g_staged;           // what the check row holds staged
std::wstring          g_query;            // the check row's own label, typed into the search box

// The row staged and searched for, and one the search must drop.
const CR::Row* CheckRow() { return CR::rows::ui_hide_thanks.row; }
const CR::Row* OtherRow() { return CR::rows::net_nick.row; }

const char* PressName(Press p) {
    switch (p) {
    case Press::Open:        return "the main menu's Settings button";
    case Press::ToOurs:      return "the page button on the game's page";
    case Press::Check:       return "our check box";
    case Press::ToGame:      return "the page button on our page";
    case Press::ToOursAgain: return "the page button the second time";
    case Press::HideAll:     return "the Hide all button";
    case Press::Search:      return "the search box";
    case Press::SwapOut:     return "the page button with a search typed, on our page";
    case Press::SwapBack:    return "the page button with a search typed, on the game's page";
    case Press::SearchAgain: return "the search box after the two swaps";
    case Press::Back:       return "the settings screen's Back button";
    case Press::Reopen:      return "the main menu's Settings button again";
    }
    return "?";
}

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}

void Next(Press p) {
    g_press = p;
    g_scrolled = false;
    PC::Forget(g_aim);
    Go(Step::Aim);
}

void Finish(RV::Outcome o, const char* fmt, ...) {
    char what[320];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(what, sizeof(what), fmt, args);
    va_end(args);
    ui::native_pointer::Release();
    MS::DevPageStays(false);
    const char* word = o == RV::Outcome::Pass ? "PASS" : o == RV::Outcome::Fail ? "FAIL" : "INVALID";
    UE_LOGI("%s: page: VERDICT %s %s", kTag, word, what);
    RV::Say(kVerdictTag, o, "%s", what);
    Go(Step::Done);
}

void* SearchBox() { return MS::Screen() ? NS::DonorField(MS::Screen(), L"textbox_search") : nullptr; }

std::wstring TextOf(void* widget, const wchar_t* cls) {
    std::wstring text;
    if (widget) calls::GetText(widget, cls, L"GetText", text);
    return text;
}

std::wstring ButtonWord() {
    void* const button = MS::PageButton();
    return TextOf(button ? U::ChildAt(button, 0) : nullptr, L"TextBlock");
}

void* Target() {
    void* const menu = g_menu.Get();
    switch (g_press) {
    case Press::Open:
    case Press::Reopen:      return menu ? NS::DonorField(menu, L"button_Settings") : nullptr;
    case Press::ToOurs:
    case Press::ToGame:
    case Press::ToOursAgain:
    case Press::SwapOut:
    case Press::SwapBack:    return MS::PageButton();
    case Press::Check:       return MS::Control(CheckRow());
    case Press::HideAll:     return MS::Screen() ? NS::DonorField(MS::Screen(), L"Button_93") : nullptr;
    case Press::Search:
    case Press::SearchAgain: return SearchBox();
    case Press::Back:        return MS::Screen() ? NS::DonorField(MS::Screen(), L"button_exit") : nullptr;
    }
    return nullptr;
}

std::optional<bool> Shown(void* widget) {
    const std::optional<uint8_t> v = widget ? U::WidgetVisibility(widget) : std::nullopt;
    if (!v) return std::nullopt;
    return *v != kCollapsed && *v != kHidden;
}

// The page as a player sees it: which list stands and what the button says. Null when it is `want`, else what is wrong.
const char* PageWrong(MS::Page want) {
    const std::optional<bool> game = Shown(MS::GameScroll()), ours = Shown(MS::Scroll());
    if (!game || !ours) return "a list's visibility cannot be read";
    const bool onOurs = want == MS::Page::Ours;
    if (*game == onOurs) return onOurs ? "the game's list is shown on our page" : "the game's list is not shown on the game's page";
    if (*ours != onOurs) return onOurs ? "our list is not shown on our page" : "our list is shown on the game's page";
    if (MS::PageShown() != want) return "the section reads the other page as shown";
    const std::wstring word = ButtonWord();
    const char* const expected = onOurs ? l10n::Tc("button", "Game settings") : l10n::Tc("button", "Multiplayer");
    if (word != coop::text::FromUtf8Lossy(expected)) return "the page button does not carry the word for this page";
    return nullptr;
}

bool AnyAreaOpen() {
    for (size_t i = 0; i < MS::SectionCount(); ++i)
        if (MS::SectionAreaExpanded(i)) return true;
    return false;
}

bool Opened() { return MS::Built() && MS::Seen().fill != g_before.fill; }

// What the press must have done: null when it has, else what is wrong while it has not.
const char* EffectWrong() {
    switch (g_press) {
    case Press::Open:
    case Press::Reopen:
        if (!Opened()) return "the settings screen was not filled";
        return PageWrong(MS::Page::Game);
    case Press::ToOurs:
    case Press::ToOursAgain:
    case Press::SwapBack:    return PageWrong(MS::Page::Ours);
    case Press::ToGame:
    case Press::SwapOut:     return PageWrong(MS::Page::Game);
    case Press::Check:       return MS::Staged(CheckRow(), g_staged) ? nullptr : "the press on our check box staged nothing";
    case Press::HideAll:     return AnyAreaOpen() ? "an area of ours stands open after Hide all" : nullptr;
    case Press::Search:
    case Press::SearchAgain: {
        bool focus = false;
        return calls::GetBool(SearchBox(), L"Widget", L"HasKeyboardFocus", focus) && focus ? nullptr
                                                                                           : "the search box took no keyboard";
    }
    case Press::Back:        return MS::Seen().back != g_before.back ? nullptr : "the screen's Back handler did not fire";
    }
    return "?";
}

void BeginShot(const char* name) {
    UE_LOGI("rig: SHOT %s", name);
    Go(Step::Shot);
}

// Under the search for the check row's label that row stays and another goes. False when not, the verdict then said.
bool JudgeFiltered(const char* when) {
    const std::optional<bool> kept = Shown(MS::RowWidget(CheckRow())), dropped = Shown(MS::RowWidget(OtherRow()));
    if (!kept || !dropped) {
        Finish(RV::Outcome::Invalid, "a row's visibility cannot be read %s", when);
        return false;
    }
    if (!*kept || *dropped) {
        Finish(RV::Outcome::Fail, "%s, under the search for the check row's label, that row is %s and another row is %s", when,
               *kept ? "shown" : "hidden", *dropped ? "shown" : "hidden");
        return false;
    }
    return true;
}

// Our button against the game's lucky button, once the picture's hold has let the row be laid out. False when the verdict
// has been said.
bool ButtonsApart() {
    void* const lucky = MS::Screen() ? NS::DonorField(MS::Screen(), L"button_lucky") : nullptr;
    ue_wrap::FVector2D at{}, size{}, lat{}, lsize{};
    if (!Rect(MS::PageButton(), at, size) || !Rect(lucky, lat, lsize)) {
        Finish(RV::Outcome::Invalid, "our page button or the game's lucky button could not be measured");
        return false;
    }
    UE_LOGI("%s: page: our button x %.0f..%.0f y %.0f..%.0f, lucky button x %.0f..%.0f y %.0f..%.0f", kTag, at.X, at.X + size.X,
            at.Y, at.Y + size.Y, lat.X, lat.X + lsize.X, lat.Y, lat.Y + lsize.Y);
    const bool overlaps = at.X + size.X > lat.X + kEdgePx && lat.X + lsize.X > at.X + kEdgePx &&
                          at.Y + size.Y > lat.Y + kEdgePx && lat.Y + lsize.Y > at.Y + kEdgePx;
    if (overlaps) Finish(RV::Outcome::Fail, "our page button overlaps the game's lucky button");
    return !overlaps;
}

// The press's effect holds: what follows it.
void Held() {
    PC::Forget(g_aim);
    switch (g_press) {
    case Press::Open:
        if (!ShowLucky()) {
            Finish(RV::Outcome::Invalid, "the game's lucky button could not be shown, so its room cannot be judged");
            return;
        }
        BeginShot("settings-page-game");
        return;
    case Press::ToOurs: BeginShot("settings-page-ours"); return;
    case Press::Check:
        UE_LOGI("%s: page: our check box staged '%s'", kTag, g_staged.c_str());
        Next(Press::ToGame);
        return;
    case Press::ToGame: Next(Press::ToOursAgain); return;
    case Press::ToOursAgain: {
        std::string staged, widget;
        if (!MS::Staged(CheckRow(), staged) || staged != g_staged || !MS::WidgetValue(CheckRow(), widget) || widget != g_staged) {
            Finish(RV::Outcome::Fail, "after the two swaps our check box no longer holds the staged value '%s' (staged '%s', box "
                                      "'%s')", g_staged.c_str(), staged.c_str(), widget.c_str());
            return;
        }
        void* const row = MS::RowWidget(CheckRow());
        g_query = TextOf(row ? NS::DonorField(row, L"textv") : nullptr, L"TextBlock");
        if (g_query.empty()) {
            Finish(RV::Outcome::Invalid, "the check row's label could not be read, so nothing can be searched for");
            return;
        }
        if (!AnyAreaOpen()) {
            Finish(RV::Outcome::Invalid, "no area of ours stands open, so Hide all cannot be judged");
            return;
        }
        Next(Press::HideAll);
        return;
    }
    case Press::HideAll: Next(Press::Search); return;
    case Press::SwapOut: Next(Press::SwapBack); return;
    case Press::SwapBack:
        if (TextOf(SearchBox(), L"EditableTextBox") != g_query) {
            Finish(RV::Outcome::Fail, "the search text did not hold across the two swaps");
            return;
        }
        if (JudgeFiltered("after the two swaps")) Next(Press::SearchAgain);
        return;
    case Press::SearchAgain:
        // To the end of the text first: the click may have set the caret inside it.
        if (!GW::PostKeyPress(VK_END)) {
            Finish(RV::Outcome::Invalid, "the game window was not found to post to");
            return;
        }
        for (size_t i = 0; i < g_query.size(); ++i)
            if (!GW::PostKeyPress(VK_BACK)) {
                Finish(RV::Outcome::Invalid, "the game window was not found to post to");
                return;
            }
        Go(Step::Rubbing);
        return;
    case Press::Search:
        for (const wchar_t c : g_query)
            if (!GW::PostChar(c)) {
                Finish(RV::Outcome::Invalid, "the game window was not found to post to");
                return;
            }
        Go(Step::Typing);
        return;
    case Press::Back: Next(Press::Reopen); return;
    case Press::Reopen:
        Finish(RV::Outcome::Pass, "the page button stands clear of the lucky one, swaps the game's list and ours and says where "
                                  "it leads, a staged value and a typed search hold across it, Hide all folds our areas, and "
                                  "Settings opens at the game's page again");
        return;
    }
}

// The box reads the whole query: its change handler has run with it, so the rows are judged now.
void TypingTick() {
    if (TextOf(SearchBox(), L"EditableTextBox") != g_query) return;
    if (JudgeFiltered("on our page")) Next(Press::SwapOut);
}

void RubbingTick() {
    if (!TextOf(SearchBox(), L"EditableTextBox").empty()) return;
    const std::optional<bool> back = Shown(MS::RowWidget(OtherRow()));
    if (!back || !*back) {
        Finish(RV::Outcome::Fail, "the search text was rubbed out and the row it had hidden did not return");
        return;
    }
    UE_LOGI("%s: page: our rows filtered by the typed search and returned", kTag);
    Next(Press::Back);
}

void ShotTick() {
    if (::GetTickCount64() - g_stepMs < kShotHoldMs) return;
    if (g_press == Press::Open && !ButtonsApart()) return;
    Next(g_press == Press::Open ? Press::ToOurs : Press::Check);
}

void ClickTick() {
    void* const w = Target();
    switch (g_step) {
    case Step::Aim:
        if (!w) return;
        if (g_press == Press::Check) {
            const char* why = "";
            const Pace pace = scroll::ToTop(MS::Scroll(), MS::RowWidget(CheckRow()), g_scrolled, "Hide thanks", why);
            if (pace == Pace::Invalid) Finish(RV::Outcome::Invalid, "%s", why);
            if (pace != Pace::Done) return;
        }
        switch (PC::AimAtWidget(g_aim, w)) {
        case PC::Aimed::Wait:     return;
        case PC::Aimed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return;
        case PC::Aimed::Covered:  Finish(RV::Outcome::Invalid, "%s: %s", PressName(g_press), PC::kCoveredText); return;
        case PC::Aimed::On:       Go(Step::Down); return;
        }
        return;
    case Step::Down:
        switch (PC::PostDown(g_aim, w)) {
        case PC::Pressed::Sent:     Go(Step::Up); return;
        case PC::Pressed::Moved:    Go(Step::Aim); return;
        case PC::Pressed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return;
        }
        return;
    case Step::Up:
        switch (PC::AwaitPress(g_aim, w, PressName(g_press))) {
        case PC::Landing::Wait:   return;
        case PC::Landing::Lost:   Go(Step::Aim); return;
        case PC::Landing::GaveUp: Finish(RV::Outcome::Invalid, "%s: %s", PressName(g_press), PC::kNeverPressedText); return;
        case PC::Landing::Landed: break;
        }
        g_before = MS::Seen();
        if (!PC::PostUp(g_aim)) {
            Finish(RV::Outcome::Invalid, "the game window was not found to post to");
            return;
        }
        Go(Step::Released);
        return;
    case Step::Released: {
        const char* wrong = EffectWrong();
        if (!wrong) {
            Held();
            return;
        }
        if (!PC::ClickHandled(g_aim)) return;
        // The click has been handled to its end: what it has not done by now it never will.
        wrong = EffectWrong();
        if (!wrong) {
            Held();
            return;
        }
        const char* const lost = PC::LostClick();
        Finish(lost ? RV::Outcome::Invalid : RV::Outcome::Fail, "%s: %s", PressName(g_press), lost ? lost : wrong);
        return;
    }
    default:
        return;
    }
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
    coop::dev::drill_cursor::EnsureInstalled();
    if (!coop::dev::drill_cursor::Installed()) {
        Finish(RV::Outcome::Invalid, "the drill cursor is not installed: run with drill_cursor=1");
        return;
    }
    g_menu.Set(menu);
    MS::DevPageStays(RedNow() == RedArm::PageStays);
    g_before = MS::Seen();
    Next(Press::Open);
}

}  // namespace

void OnFrameTail() {
    if (g_step == Step::Done) return;
    if (g_stepMs == 0) g_stepMs = ::GetTickCount64();
    const uint64_t bound = g_step == Step::WaitReady ? kReadyBoundMs : kBoundMs;
    if (::GetTickCount64() - g_stepMs > bound) {
        Finish(RV::Outcome::Invalid, "timed out at step %d, %s", static_cast<int>(g_step), PressName(g_press));
        return;
    }
    if (const char* failure = MS::BuildFailure()) {
        Finish(RV::Outcome::Fail, "the sections or their page were not built: %s", failure);
        return;
    }
    switch (g_step) {
    case Step::WaitReady: ReadyTick(); return;
    case Step::Shot:      ShotTick(); return;
    case Step::Typing:    TypingTick(); return;
    case Step::Rubbing:   RubbingTick(); return;
    case Step::Done:      return;
    default:              ClickTick(); return;
    }
}

}  // namespace coop::dev::mod_settings_drill::detail::page_arm
