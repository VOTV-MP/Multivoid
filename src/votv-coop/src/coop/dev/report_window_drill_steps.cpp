// coop/dev/report_window_drill_steps.cpp -- the eight steps of the report window drill (see coop/dev/report_window_drill.h).
// Each step posts its input, waits on an event or a state it reads, logs what it read and says FAIL at the first check that
// does not hold. The boxes are read and set through the engine's own GetText and SetText on the box in each field.

#include "report_window_drill_detail.h"
#include "report_zip.h"

#include "coop/bug_report/report_bundle.h"
#include "coop/net/end_reason.h"
#include "coop/session/join_progress.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_focus.h"
#include "ue_wrap/engine/widget_state.h"
#include "ue_wrap/engine/world_identity.h"
#include "ui/bug_report_window.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/native_dialog.h"
#include "ui/native_keys.h"
#include "ui/native_screen.h"
#include "ui/native_surface.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace coop::dev::report_window_drill::detail {
namespace {

namespace BR = coop::bug_report;
namespace BW = ui::bug_report_window;
namespace CALLS = ui::mod_settings::calls;
namespace JP = coop::join_progress;
namespace NK = ui::native_keys;
namespace ND = ui::native_dialog;
namespace NS = ui::native_screen;
namespace RV = coop::rig_verdict;
namespace RZ = coop::dev::report_zip;
namespace SF = ui::native_surface;
namespace T  = coop::text;
namespace U  = ue_wrap::umg;
namespace WI = ue_wrap::world_identity;

constexpr const wchar_t* kBoxClass = L"MultiLineEditableTextBox";
constexpr const wchar_t* kFirstLine = L"one two three four five";
constexpr const wchar_t* kSecondLine = L"second line";
constexpr const char*    kShort = "short";
// Two lines: report.txt must hold the break between them.
constexpr const char*    kSaved = "report window drill: the text of the seventh step,\nsaved into a zip";
constexpr const char*    kAsideWord = "Show in folder";   // the msgid the dialog gives its second button
constexpr float          kHappenedH = 110.f;   // what the mockup gives the box
// How long the window stands for the runner's picture, taken on the SHOT line. It decides no verdict.
constexpr unsigned long  kShotHoldMs = 3000;
// The reads in a row a re-laid-out text must hold before it is judged.
constexpr int            kSettledReads = 5;

// The final statuses the drill's listener was told. It registers after the window's, so the window has handled one by then.
std::atomic<int> g_final{0};

void OnReportStatus() {
    const BR::Phase p = BR::GetStatus().phase;
    if (p == BR::Phase::Done || p == BR::Phase::Failed) g_final.fetch_add(1);
}

// ---- reads and writes of the window, game thread ----

// The box inside a field's size box.
void* Edit(void* sizer) { return sizer ? U::ChildAt(sizer, 0) : nullptr; }

void* HappenedBox() { const BW::Parts* p = BW::DevParts(); return p ? p->happened : nullptr; }
void* SaveButton() { const BW::Parts* p = BW::DevParts(); return p ? p->save : nullptr; }

// What a multi-line box holds, its line breaks as '\n'.
bool ReadBox(void* sizer, std::string& out) {
    std::wstring w;
    void* const edit = Edit(sizer);
    if (!edit || !CALLS::GetText(edit, kBoxClass, L"GetText", w)) return false;
    w.erase(std::remove(w.begin(), w.end(), L'\r'), w.end());
    out = T::ToUtf8Exact(w);
    return true;
}

bool SetBox(void* sizer, const std::string& text) {
    void* const edit = Edit(sizer);
    return edit && CALLS::SetText(edit, kBoxClass, L"SetText", L"InText", T::FromUtf8Lossy(text.c_str()).c_str());
}

bool ReadLine(void* textBlock, std::string& out) {
    std::wstring w;
    if (!textBlock || !CALLS::GetText(textBlock, L"TextBlock", L"GetText", w)) return false;
    out = T::ToUtf8Exact(w);
    return true;
}

// Whether any of the three fields holds the keyboard; false when the focus cannot be read.
bool AnyBoxHolds(bool& any) {
    const BW::Parts* p = BW::DevParts();
    if (!p) return false;
    any = false;
    for (void* sizer : {p->happened, p->expected, p->contact}) {
        bool holds = false;
        if (!U::HoldsUserFocus(Edit(sizer), holds)) return false;
        any = any || holds;
    }
    return true;
}

// The menu's page, -1 when it cannot be read.
int MenuPage() {
    void* const menu = ue_wrap::ui_menu::GamemodeMenu();
    void* const switcher = menu ? NS::DonorField(menu, L"switcher_widgets") : nullptr;
    const auto page = switcher ? U::SwitcherIndex(switcher) : std::nullopt;
    return page ? *page : -1;
}

// ---- helpers of the drill's thread ----

// A text on one line of the log.
std::string Shown(std::string s) {
    for (size_t at = s.find('\n'); at != std::string::npos; at = s.find('\n', at + 2)) s.replace(at, 1, "\\n");
    return s;
}

bool WindowUp() { return Q([] { return BW::DevParts() != nullptr; }); }

bool OpenWindow() {
    if (Q([] { BW::Open(); return BW::DevParts() != nullptr; })) return true;
    return Say(RV::Outcome::Fail, "Open() left no window");
}

bool ReadHappened(std::string& out) {
    if (Q([&] { return ReadBox(HappenedBox(), out); })) return true;
    return Say(RV::Outcome::Invalid, "What happened could not be read");
}

// What happened must read `want`; else FAIL with what it reads.
bool Expect(const std::string& want, const char* why) {
    std::string got;
    if (!ReadHappened(got)) return false;
    if (got == want) return true;
    UE_LOGW("report_window_drill: What happened reads '%s', expected '%s'", Shown(got).c_str(), Shown(want).c_str());
    return Say(RV::Outcome::Fail, "%s: What happened reads '%s'", why, Shown(got).c_str());
}

bool SetHappened(const std::string& text) {
    if (!Q([&] { return SetBox(HappenedBox(), text); }))
        return Say(RV::Outcome::Invalid, "What happened could not be set");
    std::string got;
    if (!ReadHappened(got)) return false;
    if (got == text) return true;
    return Say(RV::Outcome::Invalid, "What happened reads '%s' after it was set to '%s'", Shown(got).c_str(), text.c_str());
}

// ---- the steps ----

bool StepOpen() {
    Step(1, "open");
    if (WindowUp()) return Say(RV::Outcome::Invalid, "the window is open before the drill opened it");
    if (!OpenWindow()) return false;
    const char* missing = nullptr;
    Q([&] {
        const BW::Parts* p = BW::DevParts();
        if (!p) return false;
        missing = !p->back ? "Back" : !p->save ? "Save report" : !p->happened ? "What happened"
                  : !p->expected ? "What you expected" : !p->contact ? "Contact" : !p->files ? "the files line"
                  : !p->status ? "the status line" : nullptr;
        return true;
    });
    if (missing) return Say(RV::Outcome::Fail, "the window has no %s", missing);
    std::string files;
    if (!WaitUntil("the files line to fill", [&] {
            const BW::Parts* p = BW::DevParts();
            return p && ReadLine(p->files, files) && !files.empty();
        }))
        return false;
    UE_LOGI("report_window_drill: step 1 open: every part is there, the files line reads '%s'", files.c_str());
    return true;
}

// The box's height in Slate units and what its text asks for.
struct Sizes {
    ue_wrap::FVector2D box{};
    ue_wrap::FVector2D want{};
};

bool ReadSizes(Sizes& s) {
    void* const sizer = HappenedBox();
    void* const edit = Edit(sizer);
    return edit && U::WidgetLocalSize(sizer, s.box) && U::WidgetDesiredSize(edit, s.want);
}

bool StepType() {
    Step(2, "type");
    std::string got;
    if (!ReadHappened(got)) return false;
    if (!got.empty()) return Say(RV::Outcome::Invalid, "What happened is not empty at the first opening: '%s'", Shown(got).c_str());
    if (!Click(&HappenedBox, "What happened")) return false;
    bool holds = false;
    if (!Q([&] { return U::HoldsUserFocus(Edit(HappenedBox()), holds); }))
        return Say(RV::Outcome::Invalid, "the keyboard focus of What happened could not be read");
    if (!holds) return Say(RV::Outcome::Fail, "the click did not give What happened the keyboard");

    const std::string first = T::ToUtf8Exact(kFirstLine);
    if (!PostText(kFirstLine) || !Expect(first, "the typed characters did not land")) return false;
    const uint32_t passedBefore = NK::EntersPassed();
    if (!PostKey(VK_RETURN) || !Expect(first + "\n", "Enter wrote no new line")) return false;
    const uint32_t passed = NK::EntersPassed() - passedBefore;
    UE_LOGI("report_window_drill: step 2 type: %u Enter passed the window", passed);
    if (passed != 1) return Say(RV::Outcome::Fail, "the window let %u Enters through for one posted into What happened", passed);
    const std::string both = first + "\n" + T::ToUtf8Exact(kSecondLine);
    if (!PostText(kSecondLine) || !Expect(both, "the second line did not land")) return false;
    UE_LOGI("report_window_drill: step 2 type: What happened reads '%s', one line break", Shown(both).c_str());

    // A line far past the box's width: it wraps, and the box keeps its height.
    Sizes before;
    if (!Q([&] { return ReadSizes(before); })) return Say(RV::Outcome::Invalid, "the box's size could not be read");
    std::wstring longText;
    for (int i = 0; i < 24; ++i) longText += L" wrap";   // 120 letters and spaces
    if (!PostText(longText.c_str()) || !Expect(both + T::ToUtf8Exact(longText), "the long line did not land")) return false;
    Sizes after, last;
    int same = 0;
    if (!WaitUntil("the long line to be laid out", [&] {
            if (!ReadSizes(after)) return false;
            const bool changed = after.want.X != before.want.X || after.want.Y != before.want.Y;
            const bool held = changed && after.want.X == last.want.X && after.want.Y == last.want.Y &&
                              after.box.Y == last.box.Y;
            last = after;
            same = held ? same + 1 : 0;
            return same >= kSettledReads;
        }))
        return false;
    UE_LOGI("report_window_drill: step 2 type: 120 more characters: the box is %.0f x %.0f, then %.0f x %.0f; its text asks "
            "%.0f x %.0f, then %.0f x %.0f", double(before.box.X), double(before.box.Y), double(after.box.X),
            double(after.box.Y), double(before.want.X), double(before.want.Y), double(after.want.X), double(after.want.Y));
    if (std::fabs(before.box.Y - kHappenedH) > 0.5f || std::fabs(after.box.Y - kHappenedH) > 0.5f)
        return Say(RV::Outcome::Fail, "the box is %.1f high before the long line and %.1f after it, expected %.0f",
                   double(before.box.Y), double(after.box.Y), double(kHappenedH));
    if (after.want.Y <= before.want.Y)
        return Say(RV::Outcome::Fail, "the long line did not wrap: the text asks %.0f x %.0f before it and %.0f x %.0f after",
                   double(before.want.X), double(before.want.Y), double(after.want.X), double(after.want.Y));
    return true;
}

bool StepEscape() {
    Step(3, "escape");
    bool holds = false;
    Q([&] { return U::HoldsUserFocus(Edit(HappenedBox()), holds); });
    if (!holds) return Say(RV::Outcome::Invalid, "What happened does not hold the keyboard before the first Escape");
    if (!PostKey(VK_ESCAPE)) return false;
    if (!WindowUp()) return Say(RV::Outcome::Fail, "the first Escape closed the window while What happened held the keyboard");
    bool any = false;
    if (!Q([&] { return AnyBoxHolds(any); })) return Say(RV::Outcome::Invalid, "the boxes' keyboard focus could not be read");
    if (any) return Say(RV::Outcome::Fail, "after the first Escape a box still holds the keyboard");
    UE_LOGI("report_window_drill: step 3 escape: after the first the window is up and no box holds the keyboard");
    if (!PostKey(VK_ESCAPE)) return false;
    if (WindowUp()) return Say(RV::Outcome::Fail, "the second Escape left the window open");
    UE_LOGI("report_window_drill: step 3 escape: the second closed the window");
    return true;
}

bool StepReopen(const std::string& typed) {
    Step(4, "reopen");
    if (!OpenWindow() || !Expect(typed, "the text is not there as it was typed")) return false;
    UE_LOGI("report_window_drill: step 4 reopen: What happened reads '%s', as before", Shown(typed).c_str());
    return true;
}

struct Screen {
    bool up = false, dialog = false;
    int page = -1, modals = 0;
    uint32_t world = 0;
    std::string happened;
};

bool ReadScreen(Screen& s) {
    s.up = BW::DevParts() != nullptr;
    s.dialog = ND::IsOpen();
    s.page = MenuPage();
    s.modals = SF::ModalCount();
    s.world = WI::Generation();
    return !s.up || ReadBox(HappenedBox(), s.happened);
}

bool StepEnter() {
    Step(5, "enter with no box");
    bool any = false;
    if (!Q([&] { return AnyBoxHolds(any); })) return Say(RV::Outcome::Invalid, "the boxes' keyboard focus could not be read");
    if (any) return Say(RV::Outcome::Invalid, "a box holds the keyboard right after the window opened");
    Screen before, after;
    if (!Q([&] { return ReadScreen(before); }) || before.page < 0)
        return Say(RV::Outcome::Invalid, "the screen could not be read before Enter (menu page %d)", before.page);
    const uint32_t passedBefore = NK::EntersPassed();
    if (!PostKey(VK_RETURN)) return false;
    const uint32_t passed = NK::EntersPassed() - passedBefore;
    if (!Q([&] { return ReadScreen(after); }))
        return Say(RV::Outcome::Invalid, "the screen could not be read after Enter");
    UE_LOGI("report_window_drill: step 5 enter: %u Enter passed the window, window up %d, dialog %d, menu page %d -> %d, "
            "modal surfaces %d -> %d, world %u -> %u", passed, after.up ? 1 : 0, after.dialog ? 1 : 0, before.page, after.page,
            before.modals, after.modals, before.world, after.world);
    if (passed != 0) return Say(RV::Outcome::Fail, "Enter passed the window with no box holding the keyboard");
    if (!after.up) return Say(RV::Outcome::Fail, "Enter closed the window");
    if (after.dialog) return Say(RV::Outcome::Fail, "Enter opened a dialog");
    if (after.page != before.page) return Say(RV::Outcome::Fail, "Enter moved the menu from page %d to %d", before.page, after.page);
    if (after.modals != before.modals)
        return Say(RV::Outcome::Fail, "Enter changed the modal surfaces from %d to %d", before.modals, after.modals);
    if (after.world != before.world) return Say(RV::Outcome::Fail, "Enter changed the world");
    if (after.happened != before.happened)
        return Say(RV::Outcome::Fail, "Enter changed What happened to '%s'", Shown(after.happened).c_str());
    return true;
}

bool StepShort() {
    Step(6, "short");
    if (!SetHappened(kShort)) return false;
    const char* const why = BR::ValidateForm(BR::Form{kShort, "", ""});
    if (!why) return Say(RV::Outcome::Invalid, "the form takes '%s': there is no sentence to look for", kShort);
    const BR::Phase was = BR::GetStatus().phase;
    if (!Click(&SaveButton, "Save report")) return false;
    bool up = false, visible = false, read = false;
    std::string line;
    Q([&] {
        const BW::Parts* p = BW::DevParts();
        up = p != nullptr;
        if (!p) return true;
        const auto v = U::WidgetVisibility(p->status);
        visible = v && *v != 1 && *v != 2;   // neither Collapsed nor Hidden
        read = ReadLine(p->status, line);
        return true;
    });
    const BR::Phase now = BR::GetStatus().phase;
    UE_LOGI("report_window_drill: step 6 short: the status line is %s and reads '%s', the report's phase %d -> %d",
            visible ? "shown" : "collapsed", line.c_str(), static_cast<int>(was), static_cast<int>(now));
    if (!up) return Say(RV::Outcome::Fail, "Save report with a short text closed the window");
    if (now != was) return Say(RV::Outcome::Fail, "Save report with a short text started a report");
    if (!visible || !read || line != l10n::T(why))
        return Say(RV::Outcome::Fail, "the status line is %s and reads '%s', expected '%s'", visible ? "shown" : "collapsed",
                   line.c_str(), l10n::T(why));
    return true;
}

// The saved zip: report.txt holds both lines of the text with the one line break between them.
bool JudgeZip(const std::wstring& path) {
    std::vector<RZ::Item> items;
    size_t zipBytes = 0;
    std::string why;
    if (!RZ::Read(path, items, zipBytes, why)) return Say(RV::Outcome::Fail, "%s", why.c_str());
    const RZ::Item* const report = RZ::Find(items, "report.txt");
    if (!report) return Say(RV::Outcome::Fail, "the zip holds no report.txt");
    if (report->body.find(kSaved) == std::string::npos) return Say(RV::Outcome::Fail, "report.txt does not hold the two lines with one line break between them");
    UE_LOGI("report_window_drill: step 7 save: the zip opens with %zu entries, %zu bytes, and report.txt holds '%s'",
            items.size(), zipBytes, Shown(kSaved).c_str());
    return true;
}

// The "Report saved" dialog: names the file, has Show in folder left of OK. Show in folder is not pressed.
bool JudgeSaved(const std::string& zipName) {
    std::vector<std::string> body;
    Q([&] { body = ND::BodyTexts(); return true; });
    const std::string first = body.empty() ? std::string() : body.front();
    if (first.find(zipName) == std::string::npos)
        return Say(RV::Outcome::Fail, "the dialog's first line reads '%s' and does not name %s", first.c_str(), zipName.c_str());
    if (!WaitUntil("the dialog to take clicks", [] { return ND::TakesClicks(); })) return false;
    bool two = false, rects = false;
    std::string label;
    float asideX = 0.f, okX = 0.f;
    Q([&] {
        void* const aside = ND::ButtonWidget(ND::Role::Aside);
        void* const ok = ND::ButtonWidget(ND::Role::Confirm);
        two = aside && ok && aside != ok;
        if (!two) return true;
        ReadLine(U::ChildAt(aside, 0), label);
        ue_wrap::FVector2D a{}, as{}, o{}, os{};
        rects = U::WidgetScreenRect(aside, a, as) && U::WidgetScreenRect(ok, o, os) && as.X > 1.f && os.X > 1.f;
        asideX = a.X;
        okX = o.X;
        return true;
    });
    if (!two) return Say(RV::Outcome::Fail, "the dialog does not have a button beside OK");
    if (label != l10n::T(kAsideWord))
        return Say(RV::Outcome::Fail, "the button beside OK reads '%s', expected '%s'", label.c_str(), l10n::T(kAsideWord));
    if (!rects) return Say(RV::Outcome::Invalid, "the dialog's buttons have no rect to compare");
    if (asideX >= okX) return Say(RV::Outcome::Fail, "Show in folder (x %.0f) is not left of OK (x %.0f)", double(asideX), double(okX));
    UE_LOGI("report_window_drill: step 7 save: the dialog reads '%s' with '%s' at x %.0f left of OK at x %.0f; not pressed",
            first.c_str(), label.c_str(), double(asideX), double(okX));
    return true;
}

bool StepSave() {
    Step(7, "save");
    if (!SetHappened(kSaved)) return false;
    Q([] { BR::OnStatusChanged(&OnReportStatus); return true; });
    const BR::Phase was = BR::GetStatus().phase;
    if (!Click(&SaveButton, "Save report")) return false;
    if (BR::GetStatus().phase == was) {
        std::string line;
        Q([&] { const BW::Parts* p = BW::DevParts(); return p && ReadLine(p->status, line); });
        return Say(RV::Outcome::Fail, "the click on Save report started no report; the status line reads '%s'", line.c_str());
    }
    UE_LOGI("report_window_drill: step 7 save: waiting for the report");
    if (!WaitUntil("the report to be done or failed", [] { return g_final.load() != 0; })) return false;
    Drain();
    BR::Status st;
    bool dialog = false, up = false;
    Q([&] {
        st = BR::GetStatus();
        dialog = ND::IsOpen("report_saved") && ND::IsShown();
        up = BW::DevParts() != nullptr;
        return true;
    });
    if (st.phase != BR::Phase::Done) return Say(RV::Outcome::Fail, "the report failed: %s", st.error.c_str());
    if (!dialog) return Say(RV::Outcome::Fail, "the report is done and no Report saved dialog is up");
    if (up) return Say(RV::Outcome::Fail, "the report is saved and the window is still open");
    if (!JudgeZip(st.zipPath)) return false;
    if (!JudgeSaved(T::ToUtf8(std::filesystem::path(st.zipPath).filename().wstring()))) return false;
    if (!Click([] { return ND::ButtonWidget(ND::Role::Confirm); }, "OK")) return false;
    if (Q([] { return ND::IsOpen("report_saved"); })) return Say(RV::Outcome::Fail, "a click on OK left the dialog open");
    UE_LOGI("report_window_drill: step 7 save: OK closed the dialog");
    return true;
}

// The end-of-session notice as a failed join raises it, and its dialog up.
bool RaiseNotice() {
    Q([] { JP::RefuseJoin(coop::net::EndReason::MasterUnreachable, ""); return true; });
    if (!WaitUntil("the Could not connect dialog", [] { return ND::IsOpen("end_reason") && ND::IsShown(); })) return false;
    if (!Q([] {
            void* const aside = ND::ButtonWidget(ND::Role::Aside);
            return aside && aside != ND::ButtonWidget(ND::Role::Confirm);
        }))
        return Say(RV::Outcome::Fail, "Could not connect has no Report a bug button beside OK");
    return true;
}

// Enter and Escape answer OK: the notice goes and no report window opens.
bool KeyAnswersOk(unsigned vk, const char* name) {
    if (!RaiseNotice() || !PostKey(vk)) return false;
    bool up = false, dialog = false, notice = false;
    Q([&] {
        up = BW::DevParts() != nullptr;
        dialog = ND::IsOpen("end_reason");
        notice = JP::NoticePending();
        return true;
    });
    UE_LOGI("report_window_drill: step 8 could not connect: after %s the dialog is %d, the notice %d, the report window %d",
            name, dialog ? 1 : 0, notice ? 1 : 0, up ? 1 : 0);
    if (up) return Say(RV::Outcome::Fail, "%s on Could not connect opened the report window", name);
    if (dialog || notice) return Say(RV::Outcome::Fail, "%s left Could not connect or its notice up", name);
    return true;
}

bool StepConnect() {
    Step(8, "could not connect");
    // The window's kept text goes first, so the code can be written into the empty box.
    if (!OpenWindow() || !SetHappened("")) return false;
    Q([] { BW::Close("drill"); return true; });
    if (WindowUp()) return Say(RV::Outcome::Invalid, "the window did not close");
    if (!KeyAnswersOk(VK_RETURN, "Enter") || !KeyAnswersOk(VK_ESCAPE, "Escape")) return false;
    if (!RaiseNotice()) return false;
    if (!WaitUntil("the dialog to take clicks", [] { return ND::TakesClicks(); })) return false;
    if (!Click([] { return ND::ButtonWidget(ND::Role::Aside); }, "Report a bug")) return false;
    bool up = false, dialog = false, notice = false;
    std::string happened;
    Q([&] {
        up = BW::DevParts() != nullptr;
        dialog = ND::IsOpen("end_reason");
        notice = JP::NoticePending();
        if (up) ReadBox(HappenedBox(), happened);
        return true;
    });
    UE_LOGI("report_window_drill: step 8 could not connect: after Report a bug the dialog is %d, the notice %d, the window %d, "
            "What happened reads '%s'", dialog ? 1 : 0, notice ? 1 : 0, up ? 1 : 0, Shown(happened).c_str());
    if (dialog || notice) return Say(RV::Outcome::Fail, "Report a bug left Could not connect or its notice up");
    if (!up) return Say(RV::Outcome::Fail, "Report a bug opened no window");
    if (happened.rfind("MV-J01", 0) != 0)
        return Say(RV::Outcome::Fail, "What happened does not start with MV-J01: '%s'", Shown(happened).c_str());
    if (!SetHappened("")) return false;
    Q([] { BW::Close("drill"); return true; });
    if (WindowUp()) return Say(RV::Outcome::Fail, "the window did not close at the end");
    return true;
}

}  // namespace

bool Steps(bool picture) {
    if (!StepOpen() || !StepType()) return false;
    if (picture) {
        UE_LOGI("rig: SHOT report-window");
        ::Sleep(kShotHoldMs);
        return true;
    }
    std::string typed;
    if (!ReadHappened(typed)) return false;
    return StepEscape() && StepReopen(typed) && StepEnter() && StepShort() && StepSave() && StepConnect();
}

}  // namespace coop::dev::report_window_drill::detail
