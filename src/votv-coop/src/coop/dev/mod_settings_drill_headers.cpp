// coop/dev/mod_settings_drill_headers.cpp -- the mod-settings drill's two arms over the section headers; both picture the main
// menu and press its Settings. headers: the Help and microphone rows (.._help.cpp, .._meter.cpp) and the rows' order, then each
// section folded by its header and all scrolled into view on our page, each header judged: it does not begin with "Multiplayer"
// or its translation, reads as built and is not cut (a header given a text no view holds proves the cut check first, else
// INVALID), then the [Forget] leg (.._content.cpp). The verdict names the game's language. Reds (mod_settings_drill_red):
// headers, meter_always, act_staged, red_forget_nothing; mods_drill=1 plants mods, else the other-mods row is judged hidden.
// pictures: the game's page with the whole button row (`rig: SHOT settings-top-row-<language>`), then each section from its
// header down, a page at a time (`rig: SHOT section-<name>`), judging nothing: PASS with the counts, or INVALID naming what it
// could not picture (the button row or lucky button outside the window included). Run lines (mp.py):
// `menudrill --config mod_settings_drill=headers --config drill_cursor=1 --verdict-tag mod-settings-headers` and
// `menudrill --config mod_settings_drill=pictures --config drill_cursor=1 --verdict-tag mod-settings-pictures --shot-dir <dir>`.

#include "mod_settings_drill_detail.h"

#include "coop/config/config_registry.h"
#include "coop/dev/game_window.h"
#include "coop/dev/posted_click.h"
#include "coop/session/rig_verdict.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/native_pointer.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"

#include <windows.h>

#include <cctype>
#include <cmath>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace coop::dev::mod_settings_drill::detail::headers {
namespace {

namespace R  = ue_wrap::reflection;
namespace U  = ue_wrap::umg;
namespace E  = ue_wrap::engine;
namespace NS = ui::native_screen;
namespace PC = coop::dev::posted_click;
namespace RV = coop::rig_verdict;
namespace MS = ui::mod_settings;
namespace GW = coop::dev::game_window;
namespace calls = ui::mod_settings::calls;

// Every wait is bounded from the step's own start and ends INVALID naming what it waited for; the first waits for the main menu,
// which is a boot's worth.
constexpr uint64_t kBoundMs = 60000;
constexpr uint64_t kReadyBoundMs = 240000;
// How long the settled window is held still for the runner's picture; it decides no verdict.
constexpr uint64_t kShotHoldMs = 3000;
// The most pictures one section takes, and how long a page down is given to move the view.
constexpr int      kMaxPages = 6;
constexpr uint64_t kPageMs = 1000;

constexpr const wchar_t* kSettingsButton = L"button_Settings";

// What the cut probe paints on the first header: a text no settings view holds on one line.
constexpr const wchar_t* kLongText =
    L"A header text so long that no settings view of any window size can hold it on one line, "
    L"however far the scroll box is moved, and so cut wherever it is painted";

// A tolerance of the widths, in the units the widths are read in: a laid-out text is within this of its allotment.
constexpr float kFitSlack = 1.0f;

enum class Press { Settings, Report, Open, Forget, Fold };
enum class Step { WaitReady, MenuHold, Aim, Down, Up, Effect, ScrollEnd, ProbeCut, Measure, TopRow, ShotTop, ShotHold, ShotPage, Done };

const char* PressName(Press p, size_t at) {
    static char buf[96];
    if (p == Press::Settings) return "the main menu's Settings button";
    if (p == Press::Report) return "the [Write a report] button";
    if (p == Press::Open) return "the [Open folder] button";
    if (p == Press::Forget) return content_section::TargetName();
    std::snprintf(buf, sizeof(buf), "the header of section %zu", at);
    return buf;
}

const char* StepWaits(Step s, Press p) {
    switch (s) {
    case Step::WaitReady:  return "the main menu, its settings screen and the watches to be up";
    case Step::MenuHold:   return "the hold for the main menu's picture";
    case Step::Aim:        return "the target to be laid out inside its view and the posted pointer to be on it";
    case Step::Down:       return "the button-down message to be posted";
    case Step::Up:         return "the target to read pressed, and the button-up message to be posted";
    case Step::ScrollEnd:  return "the mod's headers to stand in the view together, still";
    case Step::ProbeCut:   return "the probe text on the first header to be laid out and to stop changing";
    case Step::Measure:    return "the mod's headers' widths to be laid out and to stop changing";
    case Step::TopRow:
    case Step::ShotHold:   return "the hold for the picture";
    case Step::ShotTop:    return "a section's header to stand at the top of the view";
    case Step::ShotPage:   return "the view to move down a section";
    case Step::Done:       return "nothing";
    case Step::Effect:
        return p == Press::Settings ? "the settings screen to be shown and given the sections"
             : p == Press::Report   ? "the press on [Write a report] to open the report window"
             : p == Press::Open     ? "the press on [Open folder] to ask for the settings file"
             : p == Press::Forget   ? "the [Forget] leg's press to take effect"
                                    : "the section's area to fold under the press on its header";
    }
    return "?";
}

Step     g_step = Step::WaitReady;
uint64_t g_stepMs = 0;
uint64_t g_holdUntil = 0;
Press    g_press = Press::Settings;
size_t   g_at = 0;                 // the section whose header is being folded
PC::Aim  g_aim;
bool     g_scrolled = false;       // this press's scroll request was made
bool     g_classChecked = false;
size_t   g_mods = 0;               // the other mods the Help section listed, for the verdict
bool     g_sawBuilt = false;       // the sections stood in a screen: from then on their going is INVALID
std::wstring g_pageWord;           // the page button's word on the game's page, in the language in use
bool     g_endRequested = false;   // the scroll to the end of the view was requested
bool     g_painted = false;        // the first header holds the probe text, which every exit must take off
bool     g_restored = false;       // the probe text was taken off: the measure waits for the first header's own width back
float    g_desired0Before = 0.f;   // the first header's desired width before the probe text
std::wstring g_text0;              // the text the first header painted before the probe text: what every exit puts back
bool     g_sawWidth = false;       // the probe text was called cut by the width test (asks more than it is painted in)
bool     g_sawView = false;        // the probe text was called cut by the view test (reaches past the settings view)
void*    g_target = nullptr;
MS::Counts g_before;
ue_wrap::CachedObjRef g_menu;
std::vector<float> g_tops;         // each header's top on the last tick of the scroll
std::vector<float> g_last;         // each header's readings on the last tick of the measure
bool        g_pictures = false;    // the pictures arm runs: after Settings opens, pictures and no judgement
int         g_shots = 0;           // the section pictures asked of the runner
int         g_page = 1;            // which picture of the section is under way
float       g_areaTop = 0.f;       // the area's top before a page down
float       g_areaLast = 0.f;      // and on the last tick of it

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}

// The verdict, said at once and once.
void Finish(RV::Outcome o, const char* what) {
    ui::native_pointer::Release();
    help_section::End();
    meter_row::End();
    content_section::End();
    if (g_painted) {
        E::SetWidgetText(MS::SectionHeader(0), g_text0.c_str());
        g_painted = false;
    }
    const char* word = o == RV::Outcome::Pass ? "PASS" : o == RV::Outcome::Fail ? "FAIL" : "INVALID";
    const char* arm = g_pictures ? "pictures" : "headers";
    const char* tag = g_pictures ? "mod-settings-pictures" : "mod-settings-headers";
    const char* lang = l10n::ActiveLocale()[0] ? l10n::ActiveLocale() : "en";
    UE_LOGI("%s: %s: VERDICT %s %s%s%s (language %s)", kTag, arm, tag, word, what[0] ? " " : "", what, lang);
    if (g_pictures) RV::Say(tag, o, "%s", what);
    else RV::Say(tag, o, "%s (language %s)", what, lang);
    Go(Step::Done);
}

void FinishF(RV::Outcome o, const char* fmt, ...) {
    char buf[480];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    Finish(o, buf);
}

void* TargetOf() {
    if (g_press == Press::Settings) return NS::DonorField(g_menu.Get(), kSettingsButton);
    if (g_press == Press::Report) return MS::NamedControl(help_section::kReportBug);
    if (g_press == Press::Open) return MS::NamedControl(help_section::kOpenFolder);
    return g_press == Press::Forget ? content_section::Target() : MS::SectionHeader(g_at);
}

void Next(Press p, size_t at) {
    g_press = p;
    g_at = at;
    g_scrolled = false;
    g_classChecked = false;
    g_target = nullptr;
    PC::Forget(g_aim);
    Go(Step::Aim);
}

// Aims the posted pointer at the press's target, once it is in its view; false while it is not yet there to press.
void AimStep() {
    void* w = TargetOf();
    if (!w) return;
    if (!g_classChecked) {
        if (g_press != Press::Fold && R::ClassNameOf(w) != L"Button") {
            FinishF(RV::Outcome::Invalid, "%s is a %ls, not a Button: the screen changed shape", PressName(g_press, g_at),
                    R::ClassNameOf(w).c_str());
            return;
        }
        if (g_press == Press::Fold && !MS::SectionAreaExpanded(g_at)) {
            FinishF(RV::Outcome::Invalid, "the area of section %zu was built folded: its header press would open it, not fold it", g_at);
            return;
        }
        g_classChecked = true;
    }
    // The Settings button and the Forget dialog's buttons stand outside the scroll box.
    if (g_press != Press::Settings && (g_press != Press::Forget || content_section::InScroll())) {
        const char* why = "";
        const Pace pace = scroll::ToTop(MS::Scroll(), w, g_scrolled, PressName(g_press, g_at), why);
        if (pace == Pace::Invalid) Finish(RV::Outcome::Invalid, why);
        if (pace != Pace::Done) return;
    }
    switch (PC::AimAtWidget(g_aim, w)) {
    case PC::Aimed::Wait:     return;
    case PC::Aimed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return;
    case PC::Aimed::Covered:  Finish(RV::Outcome::Invalid, PC::kCoveredText); return;
    case PC::Aimed::On:       break;
    }
    // A point outside the window's client area is not on the layout a player sees: nothing pressed there is this target.
    RECT client{};
    HWND win = GW::GameWindow();
    if (!win || !::GetClientRect(win, &client) || g_aim.x < client.left || g_aim.x >= client.right || g_aim.y < client.top ||
        g_aim.y >= client.bottom) {
        FinishF(RV::Outcome::Invalid, "the press point (%ld,%ld) of %s is outside the game window's client area", g_aim.x, g_aim.y,
                PressName(g_press, g_at));
        return;
    }
    g_target = w;
    Go(Step::Down);
}

// The rows stand on the screen in the table's order: each (section, row) read off the widgets equals the table's, place by
// place. Said as soon as the screen holds the sections; false once the verdict is said.
bool OrderHolds() {
    std::vector<MS::Placed> table = MS::DevTableOrder();
    const std::vector<MS::Placed> screen = MS::DevScreenOrder();
    if (RedNow() == RedArm::Headers) {
        // The red arm: the first two neighbouring rows that differ are expected the other way round.
        for (size_t i = 0; i + 1 < table.size(); ++i) {
            if (table[i].name == table[i + 1].name) continue;
            std::swap(table[i], table[i + 1]);
            UE_LOGI("%s: headers: red arm: expecting '%s' before '%s'", kTag, table[i].name, table[i + 1].name);
            break;
        }
    }
    if (screen.empty()) {
        Finish(RV::Outcome::Invalid, "the order of the rows could not be read off the screen");
        return false;
    }
    size_t at = 0;
    while (at < table.size() && at < screen.size() && table[at].section == screen[at].section && table[at].name == screen[at].name) ++at;
    if (at == table.size() && at == screen.size()) {
        UE_LOGI("%s: headers: the screen holds %zu rows, each in the table's section and order", kTag, screen.size());
        return true;
    }
    FinishF(RV::Outcome::Fail, "the rows' order on the screen differs from the table's at place %zu: the table has %zu rows, the "
                               "screen %zu; table section %d '%s', screen section %d '%s'",
            at, table.size(), screen.size(), at < table.size() ? table[at].section : -1,
            at < table.size() ? table[at].name : "none", at < screen.size() ? screen[at].section : -1,
            at < screen.size() ? screen[at].name : "none");
    return false;
}

// Whether the widget lies inside the game window, in the desktop pixels its screen rect is in.
bool InWindow(void* widget) {
    ue_wrap::FVector2D at{}, size{};
    const HWND window = coop::dev::game_window::GameWindow();
    RECT client{};
    POINT origin{0, 0};
    return window && ::GetClientRect(window, &client) && ::ClientToScreen(window, &origin) && Rect(widget, at, size) &&
           at.X >= origin.x - 1.f && at.Y >= origin.y - 1.f && at.X + size.X <= origin.x + client.right + 1.f &&
           at.Y + size.Y <= origin.y + client.bottom + 1.f;
}

// The button row's picture is taken: it was whole only if the row and the lucky button are inside the window. Then our page.
void AfterTopRow() {
    void* const button = MS::PageButton();
    void* const lucky = MS::Screen() ? NS::DonorField(MS::Screen(), L"button_lucky") : nullptr;
    if (!button || !InWindow(U::WidgetParent(button)) || !InWindow(lucky)) {
        Finish(RV::Outcome::Invalid, "the button row could not be pictured whole: it or the lucky button is not inside the window");
        return;
    }
    MS::ShowPage(MS::Page::Ours);
    if (MS::SectionCount() == 0) {
        Finish(RV::Outcome::Invalid, "the screen holds none of the mod's sections");
        return;
    }
    g_at = 0;
    g_scrolled = false;
    Go(Step::ShotTop);   // the areas are built open
}

// The press landed: what it must have led to.
void Effect() {
    if (g_press == Press::Settings) {
        if (!MS::Built() || MS::Seen().fill == g_before.fill) return;
        g_sawBuilt = true;
        void* const button = MS::PageButton();   // the game's page stands: the button says where it leads, in the language in use
        if (button) calls::GetText(U::ChildAt(button, 0), L"TextBlock", L"GetText", g_pageWord);
        if (g_pictures) {   // the whole button row on the game's page, before ours is shown
            if (!ShowLucky()) {
                Finish(RV::Outcome::Invalid, "the game's lucky button could not be shown, so its room cannot be pictured");
                return;
            }
            UE_LOGI("rig: SHOT settings-top-row-%s", l10n::ActiveLocale()[0] ? l10n::ActiveLocale() : "en");
            ++g_shots;
            g_holdUntil = ::GetTickCount64() + kShotHoldMs;
            Go(Step::TopRow);
            return;
        }
        MS::ShowPage(MS::Page::Ours);   // the sections stand on our page
        if (MS::SectionCount() == 0) {
            Finish(RV::Outcome::Invalid, "the screen holds none of the mod's sections");
            return;
        }
        if (!OrderHolds()) return;
        std::string bad;
        if (!meter_row::Judge(bad) || !help_section::JudgeOtherMods(g_mods, bad)) {
            Finish(RV::Outcome::Fail, bad.c_str());
            return;
        }
        Next(Press::Report, 0);   // the areas are built open, so the act stands in its view
        return;
    }
    if (g_press == Press::Report) {
        const help_section::Act act = help_section::JudgeReport();
        if (act != help_section::Act::Holds) return;
        help_section::ArmPress();
        Next(Press::Open, 0);   // the areas are built open, so the act stands in its view
        return;
    }
    if (g_press == Press::Open) {
        std::string bad;
        const help_section::Act act = help_section::JudgePress(bad);
        if (act == help_section::Act::Fails) Finish(RV::Outcome::Fail, bad.c_str());
        if (act == help_section::Act::Holds) {
            content_section::Begin();
            Next(Press::Forget, 0);
        }
        return;
    }
    if (g_press == Press::Forget) {
        std::string bad;
        switch (content_section::Judge(PC::ClickHandled(g_aim), bad)) {
        case content_section::Leg::Wait:    break;
        case content_section::Leg::Press:   Next(Press::Forget, 0); break;
        case content_section::Leg::Holds:   Next(Press::Fold, 0); break;
        case content_section::Leg::Fails:   Finish(RV::Outcome::Fail, bad.c_str()); break;
        case content_section::Leg::Invalid: Finish(RV::Outcome::Invalid, bad.c_str()); break;
        }
        return;
    }
    // A player's press on the header: the area folds itself.
    if (MS::SectionAreaExpanded(g_at)) return;
    if (g_at + 1 < MS::SectionCount()) Next(Press::Fold, g_at + 1);
    else Go(Step::ScrollEnd);
}

// The section being pictured, as a verdict names it.
std::string SectionName() { return MS::SectionEnglish(g_at); }

// The picture's name: the section's English header, in lower case with dashes, and the page past the first.
std::string ShotName() {
    std::string name = MS::SectionEnglish(g_at);
    for (char& c : name) c = c == ' ' ? '-' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return g_page > 1 ? "section-" + name + "-" + std::to_string(g_page) : "section-" + name;
}

void Shoot() {
    UE_LOGI("rig: SHOT %s", ShotName().c_str());
    ++g_shots;
    g_holdUntil = ::GetTickCount64() + kShotHoldMs;
    Go(Step::ShotHold);
}

// The section's header to the top of the view, then its first picture.
void ShotTop() {
    if (!MS::SectionAreaExpanded(g_at)) {
        FinishF(RV::Outcome::Invalid, "section '%s' could not be pictured: its area stands folded", SectionName().c_str());
        return;
    }
    const std::string what = "the header of section '" + SectionName() + "'";
    const char* why = "";
    const Pace pace = scroll::ToTop(MS::Scroll(), MS::SectionHeader(g_at), g_scrolled, what.c_str(), why);
    if (pace == Pace::Invalid) FinishF(RV::Outcome::Invalid, "%s could not be pictured: %s", what.c_str(), why);
    if (pace != Pace::Done) return;
    g_page = 1;
    Shoot();
}

// The picture's hold is over: a view further down while the section goes on below it, else the next section, else the verdict.
void AfterShot() {
    ue_wrap::FVector2D stl{}, ssz{}, atl{}, asz{};
    void* const scroll = MS::Scroll();
    if (!Rect(scroll, stl, ssz) || !Rect(MS::SectionArea(g_at), atl, asz)) {
        FinishF(RV::Outcome::Invalid, "section '%s' could not be pictured: its rect or the settings view's could not be read",
                SectionName().c_str());
        return;
    }
    if (atl.Y + asz.Y > stl.Y + ssz.Y + 1.f) {
        ue_wrap::FVector2D view{};
        float offset = 0.f, end = 0.f;
        if (!U::WidgetLocalSize(scroll, view) || !U::ScrollOffset(scroll, offset) || !U::ScrollOffsetOfEnd(scroll, end)) {
            FinishF(RV::Outcome::Invalid, "section '%s' could not be pictured past page %d: the view's scroll could not be read",
                    SectionName().c_str(), g_page);
            return;
        }
        // At the end of the box's scroll there is nothing further to show.
        if (offset < end - 1.f) {
            if (g_page >= kMaxPages) {
                FinishF(RV::Outcome::Invalid, "section '%s' goes on past the cap of %d pictures", SectionName().c_str(), kMaxPages);
                return;
            }
            if (!U::SetScrollOffset(scroll, std::fmin(offset + view.Y * 0.9f, end))) {
                FinishF(RV::Outcome::Invalid, "section '%s' could not be pictured past page %d: the view did not take a scroll",
                        SectionName().c_str(), g_page);
                return;
            }
            ++g_page;
            g_areaTop = g_areaLast = atl.Y;
            Go(Step::ShotPage);
            return;
        }
    }
    if (++g_at >= MS::SectionCount()) {
        FinishF(RV::Outcome::Pass, "%zu sections, %d pictures", MS::SectionCount(), g_shots);
        return;
    }
    g_scrolled = false;
    Go(Step::ShotTop);
}

// The page down has landed: the area moved and stands still.
void ShotPage() {
    ue_wrap::FVector2D atl{}, asz{};
    if (!Rect(MS::SectionArea(g_at), atl, asz)) return;
    const bool still = std::fabs(atl.Y - g_areaLast) < 0.5f;
    g_areaLast = atl.Y;
    if (!still) return;
    if (std::fabs(atl.Y - g_areaTop) < 0.5f) {
        if (::GetTickCount64() - g_stepMs >= kPageMs)
            FinishF(RV::Outcome::Invalid, "section '%s' could not be pictured at page %d: the view did not move down",
                    SectionName().c_str(), g_page);
        return;
    }
    Shoot();
}

// One header's readings, in the order the judge reads them.
struct Reading {
    std::string  text;                 // what the header paints now, as the log shows it (ASCII, the rest a '?')
    std::wstring wide;                 // the same, whole: what the judge compares
    ue_wrap::FVector2D desired{}, local{};   // the width its text asks for, and the width it is painted in (Slate units)
    ue_wrap::FVector2D tl{}, sz{};     // its place on screen (absolute pixels)
};

bool Read(size_t i, Reading& r) {
    void* h = MS::SectionHeader(i);
    std::wstring text;
    if (!h || !calls::GetText(h, L"TextBlock", L"GetText", text)) return false;
    r.text = calls::Narrow(text);
    r.wide = text;
    return U::WidgetDesiredSize(h, r.desired) && U::WidgetLocalSize(h, r.local) && Rect(h, r.tl, r.sz) && r.desired.X > 0.f && r.local.X > 0.f;
}

// Every header stands in the settings view and no top moved since the last tick: the scroll the box held back has been done.
bool InViewTogether() {
    const size_t n = MS::SectionCount();
    g_tops.resize(n, -1e9f);
    bool all = true;
    for (size_t i = 0; i < n; ++i) {
        void* h = MS::SectionHeader(i);
        ue_wrap::FVector2D tl{}, sz{};
        if (!InView(MS::Scroll(), h) || !Rect(h, tl, sz)) {
            all = false;
            g_tops[i] = -1e9f;
            continue;
        }
        if (std::fabs(tl.Y - g_tops[i]) >= 0.5f) all = false;
        g_tops[i] = tl.Y;
    }
    return all;
}

// The widths of every header are laid out and equal on two ticks running, and the first header's desired width is where its text
// was last set to put it: moved off its own while the probe text is on it, back on its own once taken off.
bool MeasureSettled(std::vector<Reading>& rs) {
    const size_t n = MS::SectionCount();
    rs.assign(n, Reading{});
    std::vector<float> now;
    for (size_t i = 0; i < n; ++i) {
        if (!Read(i, rs[i])) return false;
        now.push_back(rs[i].desired.X);
        now.push_back(rs[i].local.X);
        now.push_back(rs[i].sz.X);
    }
    const bool same = now == g_last;
    g_last = now;
    const bool moved = std::fabs(rs[0].desired.X - g_desired0Before) >= 0.5f;
    const bool placed = g_painted ? moved : (!g_restored || !moved);
    return same && placed;
}

std::wstring Wide(const std::string& utf8) { return coop::text::FromUtf8Lossy(utf8.c_str()); }

// Whether a header begins with the page button's word, in English or in the language in use: the page says it already.
bool SaysMultiplayer(const std::wstring& s) {
    const std::wstring english = L"Multiplayer";
    return s.compare(0, english.size(), english) == 0 || (!g_pageWord.empty() && s.compare(0, g_pageWord.size(), g_pageWord) == 0);
}

// Whether a header is cut, by either of two tests: its text asks for more width than it is painted in (width), or it reaches past
// the settings view (view). `why` is empty when it fits, else it says the first test that fired.
struct Cut {
    bool width = false, view = false;
    std::string why;
};

Cut CutOf(const Reading& r, const ue_wrap::FVector2D& stl, const ue_wrap::FVector2D& ssz) {
    Cut c;
    char buf[400];
    c.width = r.desired.X > r.local.X + kFitSlack;
    c.view = r.tl.X < stl.X - 1.f || r.tl.X + r.sz.X > stl.X + ssz.X + 1.f;
    if (c.width) {
        std::snprintf(buf, sizeof(buf), "the header '%.120s' is cut: its text asks %.0f wide and is painted in %.0f", r.text.c_str(),
                      double(r.desired.X), double(r.local.X));
        c.why = buf;
    } else if (c.view) {
        std::snprintf(buf, sizeof(buf), "the header '%.120s' is cut by the settings view: it asks %.0f wide and is painted in %.0f, from x "
                      "%.0f to %.0f, in a view from x %.0f to %.0f", r.text.c_str(), double(r.desired.X), double(r.local.X),
                      double(r.tl.X), double(r.tl.X + r.sz.X), double(stl.X), double(stl.X + ssz.X));
        c.why = buf;
    }
    return c;
}

// The judge: each header, in order; the first that fails is named with both widths. FAIL is said at once.
void Judge(const std::vector<Reading>& rs) {
    const size_t n = rs.size();
    ue_wrap::FVector2D stl{}, ssz{};
    if (!Rect(MS::Scroll(), stl, ssz)) {
        Finish(RV::Outcome::Invalid, "the settings view's rect could not be read");
        return;
    }
    float widest = 0.f, widestAllot = 0.f;
    std::string widestName;
    for (size_t i = 0; i < n; ++i) {
        const Reading& r = rs[i];
        const std::string title = MS::SectionTitle(i);
        UE_LOGI("%s: headers: section %zu '%s' paints '%s': asks %.0f, painted in %.0f; x %.0f..%.0f in the view %.0f..%.0f", kTag, i,
                title.c_str(), r.text.c_str(), double(r.desired.X), double(r.local.X), double(r.tl.X), double(r.tl.X + r.sz.X),
                double(stl.X), double(stl.X + ssz.X));
        if (SaysMultiplayer(Wide(title))) {
            FinishF(RV::Outcome::Fail, "the header of section %zu, '%s', begins with the page button's word in its looked-up title",
                    i, title.c_str());
            return;
        }
        if (SaysMultiplayer(r.wide)) {
            FinishF(RV::Outcome::Fail, "the header of section %zu paints '%s', which begins with the page button's word; it asks "
                                       "%.0f wide and is painted in %.0f", i, r.text.c_str(), double(r.desired.X), double(r.local.X));
            return;
        }
        const Cut cut = CutOf(r, stl, ssz);
        if (!cut.why.empty()) {
            Finish(RV::Outcome::Fail, cut.why.c_str());
            return;
        }
        if (r.wide != Wide(title)) {
            FinishF(RV::Outcome::Fail, "the header of section %zu paints '%s' and was built as '%s'; it asks %.0f wide and is painted "
                                       "in %.0f", i, r.text.c_str(), title.c_str(), double(r.desired.X), double(r.local.X));
            return;
        }
        if (r.desired.X > widest) {
            widest = r.desired.X;
            widestAllot = r.local.X;
            widestName = r.text;
        }
    }
    UE_LOGI("%s: headers: all %zu headers read as built; the widest, '%s', asks %.0f and is painted in %.0f", kTag, n,
            widestName.c_str(), double(widest), double(widestAllot));
    FinishF(RV::Outcome::Pass,
            "the %zu headers of the mod's sections are bare names, read as built and fit the width they are painted in and the "
            "settings view; the cut check saw the probe text by its %s test; the microphone row stands in Open mic alone; Help "
            "lists %zu other mods, [Write a report] opens the report window, [Open folder] asks for the settings file; "
            "[Forget] forgets only by its Forget",
            n, g_sawWidth && g_sawView ? "width and view" : g_sawWidth ? "width" : "view", g_mods);
}

// The proof of the cut check, in the run itself: the first header is given a text no view holds, and once it is laid out the check
// must call it cut. The header's own text is put back before the verdict of the probe is acted on.
void ProbeCut() {
    if (!g_painted) {
        Reading r;
        if (!Read(0, r)) return;
        g_desired0Before = r.desired.X;
        g_text0 = r.wide;
        g_last.clear();
        g_painted = E::SetWidgetText(MS::SectionHeader(0), kLongText);
        if (!g_painted) Finish(RV::Outcome::Invalid, "the first header did not take the probe text");
        return;
    }
    std::vector<Reading> rs;
    if (!MeasureSettled(rs)) return;
    ue_wrap::FVector2D stl{}, ssz{};
    if (!Rect(MS::Scroll(), stl, ssz)) {
        Finish(RV::Outcome::Invalid, "the settings view's rect could not be read");
        return;
    }
    const Cut cut = CutOf(rs[0], stl, ssz);
    if (cut.why.empty()) {
        // The probe is the instrument's own input: a check that misses it is an instrument that cannot measure, not a header at fault.
        FinishF(RV::Outcome::Invalid, "the cut check does not see a cut header: the probe text asks %.0f wide and is painted in %.0f, from x "
                                      "%.0f to %.0f, in a view from x %.0f to %.0f", double(rs[0].desired.X), double(rs[0].local.X),
                double(rs[0].tl.X), double(rs[0].tl.X + rs[0].sz.X), double(stl.X), double(stl.X + ssz.X));
        return;
    }
    g_sawWidth = cut.width;
    g_sawView = cut.view;
    UE_LOGI("%s: headers: the cut check sees the probe text (width test %s, view test %s): %s", kTag, cut.width ? "fired" : "quiet",
            cut.view ? "fired" : "quiet", cut.why.c_str());
    E::SetWidgetText(MS::SectionHeader(0), g_text0.c_str());
    g_painted = false;
    g_restored = true;
    g_last.clear();
    Go(Step::Measure);
}

void Tick() {
    if (g_step == Step::Done) return;
    if (g_stepMs == 0) g_stepMs = ::GetTickCount64();
    const uint64_t bound = g_step == Step::WaitReady ? kReadyBoundMs : kBoundMs;
    if (g_step != Step::ShotHold && ::GetTickCount64() - g_stepMs > bound) {
        const std::string at = g_step >= Step::ShotTop ? "section '" + SectionName() + "'" : PressName(g_press, g_at);
        FinishF(RV::Outcome::Invalid, "timed out waiting for %s (step %d, %s)", StepWaits(g_step, g_press), static_cast<int>(g_step),
                at.c_str());
        return;
    }
    if (g_sawBuilt && !MS::Built()) {
        FinishF(RV::Outcome::Invalid, "the settings screen was destroyed while waiting for %s", StepWaits(g_step, g_press));
        return;
    }

    switch (g_step) {
    case Step::WaitReady: {
        void* menu = ue_wrap::ui_menu::GamemodeMenu();
        if (!menu || ue_wrap::ui_menu::IsPauseInstance(menu)) return;
        if (!NS::DonorField(menu, L"umg_settings")) return;
        const char* dead = "";
        const MS::WatchState w = MS::Watches(&dead);
        if (w == MS::WatchState::Pending) return;
        if (w == MS::WatchState::Dead) {
            FinishF(RV::Outcome::Invalid, "the watch on %s is dead", dead);
            return;
        }
        g_menu.Set(menu);
        g_before = MS::Seen();
        // The main menu first: its update-check line names the Connection section, and a longer name is a longer line there.
        UE_LOGI("rig: SHOT settings-menu-line");
        g_holdUntil = ::GetTickCount64() + kShotHoldMs;
        Go(Step::MenuHold);
        return;
    }

    case Step::MenuHold:
        if (::GetTickCount64() < g_holdUntil) return;
        Next(Press::Settings, 0);
        return;

    case Step::Aim:
        AimStep();
        return;

    case Step::Down:
        switch (PC::PostDown(g_aim, g_target)) {
        case PC::Pressed::Sent:     break;
        case PC::Pressed::Moved:    Go(Step::Aim); return;   // the target moved since the aim settled: aim again
        case PC::Pressed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); return;
        }
        Go(Step::Up);
        return;

    case Step::Up:
        // A header is no UButton: it has no press state, and AwaitPress lets it through.
        switch (PC::AwaitPress(g_aim, g_target, PressName(g_press, g_at))) {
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

    case Step::ScrollEnd: {
        // The last header at the foot of the view: the mod's folded headers together.
        if (!g_endRequested) {
            g_endRequested = true;
            if (!U::ScrollWidgetIntoView(MS::Scroll(), MS::SectionHeader(MS::SectionCount() - 1), false, U::ScrollWhere::BottomOrRight))
                Finish(RV::Outcome::Invalid, "the scroll box did not take the request to show the last header");
            return;
        }
        if (!InViewTogether()) return;
        for (size_t i = 0; i < MS::SectionCount(); ++i) {
            if (MS::SectionAreaExpanded(i)) {
                FinishF(RV::Outcome::Invalid, "the area of section %zu is open after its header press", i);
                return;
            }
        }
        Go(Step::ProbeCut);
        return;
    }

    case Step::ProbeCut:
        ProbeCut();
        return;

    case Step::Measure: {
        std::vector<Reading> rs;
        if (!MeasureSettled(rs)) return;
        Judge(rs);
        return;
    }

    case Step::TopRow:
        if (::GetTickCount64() < g_holdUntil) return;
        AfterTopRow();
        return;

    case Step::ShotTop:
        ShotTop();
        return;

    case Step::ShotHold:
        if (::GetTickCount64() < g_holdUntil) return;
        AfterShot();
        return;

    case Step::ShotPage:
        ShotPage();
        return;

    case Step::Done:
        return;
    }
}

}  // namespace

void OnFrameTail(bool pictures) {
    g_pictures = pictures;
    Tick();
}

}  // namespace coop::dev::mod_settings_drill::detail::headers
