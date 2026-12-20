// coop/dev/mod_settings_drill_headers.cpp -- the mod-settings drill's headers arm: at the main menu the drill presses Settings, folds
// each of the mod's sections through its header's own press, scrolls so the game's last sections and the mod's are in view
// together, and judges each header: its text starts with "Multiplayer: " in English or, in any other language, with the text the
// first header has up to its colon (ASCII or full-width); it reads as the section was built; and it is not cut (the width its text
// asks for fits the width it is painted in, and the header lies inside the settings view). A header that fails is named, with its
// widths when it is cut. Before the real judgement the cut check is proved in the same run: the first header is given a text no
// view holds, and the check must call it cut, else the run ends INVALID (an instrument that cannot measure). The header's own
// text is put back on every exit, the headers are judged as they were built, and the window is then held still, with the line
// `rig: SHOT settings-headers`, for the runner's picture. The language is the one the game started in (ui.language takes effect
// at the next start) and is named in the verdict.
// Run line (mp.py): `menudrill --config mod_settings_drill=headers --config drill_cursor=1 --verdict-tag mod-settings-headers`.
// See coop/dev/mod_settings_drill.h.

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

#include <windows.h>

#include <cmath>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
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

constexpr const char* kVerdictTag = "mod-settings-headers";

// Every wait is bounded from the step's own start and ends INVALID naming what it waited for; the first waits for the main menu,
// which is a boot's worth.
constexpr uint64_t kBoundMs = 60000;
constexpr uint64_t kReadyBoundMs = 240000;
// How long the settled window is held still for the runner's picture; it decides no verdict.
constexpr uint64_t kShotHoldMs = 3000;

constexpr const wchar_t* kSettingsButton = L"button_Settings";

// What the cut probe paints on the first header: a text no settings view holds on one line.
constexpr const wchar_t* kLongText =
    L"Multiplayer: a header text so long that no settings view of any window size can hold it on one line, "
    L"however far the scroll box is moved, and so cut wherever it is painted";

// A tolerance of the widths, in the units the widths are read in: a laid-out text is within this of its allotment.
constexpr float kFitSlack = 1.0f;

enum class Press { Settings, Fold };
enum class Step { WaitReady, MenuHold, Aim, Down, Up, Effect, ScrollEnd, ProbeCut, Measure, Hold, Done };

const char* PressName(Press p, size_t at) {
    static char buf[96];
    if (p == Press::Settings) return "the main menu's Settings button";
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
    case Step::ScrollEnd:  return "the four headers to stand in the view together, still";
    case Step::ProbeCut:   return "the probe text on the first header to be laid out and to stop changing";
    case Step::Measure:    return "the four headers' widths to be laid out and to stop changing";
    case Step::Hold:       return "the hold for the picture";
    case Step::Done:       return "nothing";
    case Step::Effect:
        return p == Press::Settings ? "the settings screen to be shown and given the sections"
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
bool     g_sawBuilt = false;       // the sections stood in a screen: from then on their going is INVALID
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

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}

// The verdict, said at once and once.
void Finish(RV::Outcome o, const char* what) {
    ui::native_pointer::Release();
    if (g_painted) {
        E::SetWidgetText(MS::SectionHeader(0), g_text0.c_str());
        g_painted = false;
    }
    const char* word = o == RV::Outcome::Pass ? "PASS" : o == RV::Outcome::Fail ? "FAIL" : "INVALID";
    const char* lang = l10n::ActiveLocale()[0] ? l10n::ActiveLocale() : "en";
    UE_LOGI("%s: headers: VERDICT %s %s%s%s (language %s)", kTag, kVerdictTag, word, what[0] ? " " : "", what, lang);
    RV::Say(kVerdictTag, o, "%s (language %s)", what, lang);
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
    return g_press == Press::Settings ? NS::DonorField(g_menu.Get(), kSettingsButton) : MS::SectionHeader(g_at);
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
        if (g_press == Press::Settings && R::ClassNameOf(w) != L"Button") {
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
    if (g_press == Press::Fold) {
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

// The press landed: what it must have led to.
void Effect() {
    if (g_press == Press::Settings) {
        if (!MS::Built() || MS::Seen().fill == g_before.fill) return;
        g_sawBuilt = true;
        if (MS::SectionCount() == 0) {
            Finish(RV::Outcome::Invalid, "the screen holds none of the mod's sections");
            return;
        }
        Next(Press::Fold, 0);
        return;
    }
    // A player's press on the header: the area changes its own state.
    if (MS::SectionAreaExpanded(g_at)) return;
    if (g_at + 1 < MS::SectionCount()) Next(Press::Fold, g_at + 1);
    else Go(Step::ScrollEnd);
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

// The interface is in English when no catalogue contributed: ActiveLocale is empty then.
bool English() {
    const char* lang = l10n::ActiveLocale();
    return !lang[0] || std::string(lang) == "en";
}

// The text of a header up to and with its colon, ASCII or full-width; empty when it has none.
std::string UpToColon(const std::string& title) {
    const size_t a = title.find(':');
    const size_t w = title.find("\xEF\xBC\x9A");
    if (a != std::string::npos && (w == std::string::npos || a < w)) return title.substr(0, a + 1);
    if (w != std::string::npos) return title.substr(0, w + 3);
    return std::string();
}

// What every header must start with: in English the literal "Multiplayer: "; in any other language the text the first header
// has up to its colon, which every other header must share.
std::string RequiredPrefix() { return English() ? std::string("Multiplayer: ") : UpToColon(MS::SectionTitle(0)); }

bool StartsWith(const std::wstring& s, const std::wstring& p) { return !p.empty() && s.compare(0, p.size(), p) == 0; }
std::wstring Wide(const std::string& utf8) { return coop::text::FromUtf8Lossy(utf8.c_str()); }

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
    const std::string prefix = RequiredPrefix();
    const std::wstring widePrefix = Wide(prefix);
    ue_wrap::FVector2D stl{}, ssz{};
    if (prefix.empty()) {
        FinishF(RV::Outcome::Fail, "the first section's header '%s' has no colon, so the headers share no prefix",
                MS::SectionTitle(0).c_str());
        return;
    }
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
        if (!StartsWith(Wide(title), widePrefix)) {
            FinishF(RV::Outcome::Fail, "the header of section %zu, '%s', does not start with '%s' in its looked-up title", i,
                    title.c_str(), prefix.c_str());
            return;
        }
        if (!StartsWith(r.wide, widePrefix)) {
            FinishF(RV::Outcome::Fail, "the header of section %zu paints '%s', which does not start with '%s'; it asks %.0f wide and "
                                       "is painted in %.0f", i, r.text.c_str(), prefix.c_str(), double(r.desired.X), double(r.local.X));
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
    // The picture is of the window these readings were taken in: said only now, held, and then the verdict.
    UE_LOGI("rig: SHOT settings-headers");
    g_holdUntil = ::GetTickCount64() + kShotHoldMs;
    UE_LOGI("%s: headers: all %zu headers read as built under '%s'; the widest, '%s', asks %.0f and is painted in %.0f", kTag, n,
            prefix.c_str(), widestName.c_str(), double(widest), double(widestAllot));
    Go(Step::Hold);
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
    const bool holds = g_step == Step::Hold;
    const uint64_t bound = g_step == Step::WaitReady ? kReadyBoundMs : kBoundMs;
    if (!holds && ::GetTickCount64() - g_stepMs > bound) {
        FinishF(RV::Outcome::Invalid, "timed out waiting for %s (step %d, press %s)", StepWaits(g_step, g_press), static_cast<int>(g_step),
                PressName(g_press, g_at));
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
        // The main menu first: its update-check line names the General section, and a longer name is a longer line there.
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
        // The last header at the foot of the view: the four folded headers and, above them, the game's last sections.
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

    case Step::Hold:
        if (::GetTickCount64() < g_holdUntil) return;
        FinishF(RV::Outcome::Pass, "the %zu headers of the mod's sections start with '%s', read as built and fit the width they are "
                                   "painted in and the settings view; the cut check saw the probe text by its %s test",
                MS::SectionCount(), RequiredPrefix().c_str(),
                g_sawWidth && g_sawView ? "width and view" : g_sawWidth ? "width" : "view");
        return;

    case Step::Done:
        return;
    }
}

}  // namespace

void OnFrameTail() { Tick(); }

}  // namespace coop::dev::mod_settings_drill::detail::headers
