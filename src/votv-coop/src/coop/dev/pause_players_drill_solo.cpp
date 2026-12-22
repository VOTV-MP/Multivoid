// coop/dev/pause_players_drill_solo.cpp -- the arms the host runs alone on the Players page: open, perf, stale, armtwice,
// reconcile, resume, joinleave, clipboard, listed, highlight, ownmic and port. See coop/dev/pause_players_drill.h.

#include "pause_players_drill_detail.h"

#include "mod_settings_drill_detail.h"

#include "coop/commands/command_sync.h"
#include "coop/dev/posted_click.h"
#include "coop/input/clipboard.h"
#include "coop/net/protocol.h"   // kDefaultPort
#include "coop/notice/hint_feed.h"
#include "coop/session/host_code.h"
#include "coop/session/host_state.h"
#include "coop/voice/voice_chat.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/native_screen.h"
#include "ui/pause_players/pause_players.h"
#include "ui/pause_players/pause_players_dev.h"
#include "ui/pause_players/pause_players_model.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <optional>
#include <string>
#include <vector>

namespace coop::dev::pause_players_drill::detail {
namespace {

namespace U   = ue_wrap::umg;
namespace NS  = ui::native_screen;
namespace RV  = coop::rig_verdict;
namespace PP  = ui::pause_players;
namespace Dev = ui::pause_players::dev;
namespace M   = ui::pause_players::model;
namespace CB  = coop::input::clipboard;

// ---- open ------------------------------------------------------------------------------------------------------------------

Res OpenCallResume() {
    g_resume0 = Dev::Seen().resume;
    CallMenu(L"resume");
    return Res::Done;
}

Res OpenJudge() {
    if (Dev::Seen().resume == g_resume0) return Res::Wait;
    const Dev::Counts& c = Dev::Seen();
    if (c.enter != 1 || c.resume != 1 || c.built != 1 || Dev::PageShownNow()) {
        FinishF(RV::Outcome::Fail, "enterPause x%u, resume x%u, page builds %u, still shown %d", c.enter, c.resume, c.built,
                Dev::PageShownNow() ? 1 : 0);
        return Res::Wait;
    }
    Finish(RV::Outcome::Pass, "enterPause and resume fired once each; the page built with every delegate bound and resume closed it");
    return Res::Wait;
}

// ---- perf ------------------------------------------------------------------------------------------------------------------

double Pct(std::vector<double>& v, double p) {
    std::sort(v.begin(), v.end());
    return v[(std::min)(v.size() - 1, static_cast<size_t>(p * static_cast<double>(v.size())))];
}

Res PerfJudge() {
    const int live = Dev::LiveCards();
    if (live > 10) {
        FinishF(RV::Outcome::Fail, "%d card widgets are live at 100 rows (at most 10 are allowed)", live);
        return Res::Wait;
    }
    // Only a sample that changed something is judged: an apply that rebound a card in the window (ranks 0..8 at the open) and a
    // scroll step that moved the window. A sample that changed nothing measures an early return and is left out.
    constexpr int kSamples = 3000;
    constexpr int kMaxTries = 4 * kSamples;
    std::vector<double> apply, scroll;
    apply.reserve(kSamples);
    scroll.reserve(kSamples);
    using Clock = std::chrono::steady_clock;
    for (int i = 0; i < kMaxTries && static_cast<int>(apply.size()) < kSamples; ++i) {
        const auto a = Clock::now();
        const bool changed = Dev::TouchRow(i % 9);
        const double us = std::chrono::duration<double, std::micro>(Clock::now() - a).count();
        if (changed) apply.push_back(us);
    }
    for (int i = 0; i < kMaxTries && static_cast<int>(scroll.size()) < kSamples; ++i) {
        const auto a = Clock::now();
        const bool changed = Dev::ScrollList(static_cast<float>((i % 93) * 64));
        const double us = std::chrono::duration<double, std::micro>(Clock::now() - a).count();
        if (changed) scroll.push_back(us);
    }
    if (static_cast<int>(apply.size()) < kSamples || static_cast<int>(scroll.size()) < kSamples) {
        FinishF(RV::Outcome::Invalid, "only %zu apply and %zu scroll samples changed anything in %d tries", apply.size(), scroll.size(),
                kMaxTries);
        return Res::Wait;
    }
    const double a50 = Pct(apply, 0.5), a99 = Pct(apply, 0.99), s50 = Pct(scroll, 0.5), s99 = Pct(scroll, 0.99);
    UE_LOGI("pause_players_drill: perf over %d samples: apply p50 %.0f us p99 %.0f us, scroll p50 %.0f us p99 %.0f us", kSamples,
            a50, a99, s50, s99);
    // The bounds come from the baseline run of this arm on this code (rig p8: apply p99 11 us, scroll p99 81 us, measured over
    // every sample, the no-op ones included), set at about 20 times and 12 times that: a regression to a full-page rebind per
    // row change or per scroll step (hundreds of reflected calls) crosses them; a rig's noise does not.
    constexpr double kApplyP99Us = 250.0;
    constexpr double kScrollP99Us = 1000.0;
    if (a99 > kApplyP99Us || s99 > kScrollP99Us) {
        FinishF(RV::Outcome::Fail, "p99 over the bound: apply %.0f us (bound %.0f), scroll %.0f us (bound %.0f)", a99, kApplyP99Us, s99,
                kScrollP99Us);
        return Res::Wait;
    }
    FinishF(RV::Outcome::Pass, "%d live cards at 100 rows; apply p50 %.0f p99 %.0f us, scroll p50 %.0f p99 %.0f us", live, a50,
            a99, s50, s99);
    return Res::Wait;
}

// ---- stale -----------------------------------------------------------------------------------------------------------------

Res PickCard() {
    const M::Entry* e = M::At(2);
    if (!e) {
        Invalid("the model has no third row");
        return Res::Wait;
    }
    if (Press(Dev::CardButton(2), "a card") == Res::Wait) return Res::Wait;
    g_picked = M::PickedNo();
    if (g_picked != e->playerNo) {
        FinishF(RV::Outcome::Fail, "the press on card 2 picked player %u, not %u", static_cast<unsigned>(g_picked),
                static_cast<unsigned>(e->playerNo));
        return Res::Wait;
    }
    return Res::Done;
}

Res ScrollAway() {
    Dev::ScrollList(6.f * 64.f);
    coop::command_sync::RemoveReplyObserver(&OnReply);
    coop::command_sync::AddReplyObserver(&OnReply);
    g_replies = 0;
    g_reply.clear();
    return Res::Done;
}

Res PressKick() { return Press(Dev::BandButton(4), "the Kick button"); }

Res StaleJudge() {
    if (g_replies == 0) return Res::Wait;
    const std::string want = "#" + std::to_string(g_picked);
    if (g_reply.find(want) == std::string::npos) {
        FinishF(RV::Outcome::Fail, "the host's reply does not name the picked player %s (the press acted on another row)",
                want.c_str());
        return Res::Wait;
    }
    Finish(RV::Outcome::Pass, "after a scroll, Kick acted on the picked player");
    return Res::Wait;
}

// ---- armtwice --------------------------------------------------------------------------------------------------------------

Res PickCardOne() {
    const M::Entry* e = M::At(1);
    if (!e) {
        Invalid("the model has no second row");
        return Res::Wait;
    }
    if (Press(Dev::CardButton(1), "a card") == Res::Wait) return Res::Wait;
    g_picked = M::PickedNo();
    coop::command_sync::AddReplyObserver(&OnReply);
    g_replies = 0;
    return Res::Done;
}

// The two arming buttons: the step's argument is the band button's number, 5 for Ban or 3 for the crematorium.
int ArmButton() { return Arg() ? std::atoi(Arg()) : -1; }
const wchar_t* ArmedLabel() { return ArmButton() == 5 ? L"Confirm ban" : L"Confirm crematorium"; }
const char* ArmName() { return ArmButton() == 5 ? "Ban" : "crematorium"; }

Res PressArm() { return Press(Dev::BandButton(ArmButton()), "the arming button"); }

// A first press only arms. The label reads armed, or else the press acted (the red) and the host's reply says so: the verdict is
// the event, never a count.
Res ArmFirstJudge() {
    if (g_replies != 0) {
        FinishF(RV::Outcome::Fail, "the first %s press acted: the host answered it", ArmName());
        return Res::Wait;
    }
    return Dev::BandLabel(ArmButton()) == ArmedLabel() ? Res::Done : Res::Wait;
}

// A ping change of the armed player's row, through the model's own entry, leaves the arm in place.
Res ArmKeptJudge() {
    if (g_replies != 0) {
        FinishF(RV::Outcome::Fail, "the %s answered before its second press", ArmName());
        return Res::Wait;
    }
    Dev::TouchRow(M::PickedRank());
    if (Dev::BandLabel(ArmButton()) != ArmedLabel()) {
        FinishF(RV::Outcome::Fail, "a ping change of the picked row dropped the armed %s", ArmName());
        return Res::Wait;
    }
    return Res::Done;
}

Res ArmSecondJudge() {
    if (g_replies == 0) return Res::Wait;
    if (g_reply.find("#" + std::to_string(g_picked)) == std::string::npos) {
        FinishF(RV::Outcome::Fail, "the second %s press's reply does not name the picked player", ArmName());
        return Res::Wait;
    }
    FinishF(RV::Outcome::Pass, "the first %s press only armed and kept through a ping change, the second acted on the picked player",
            ArmName());
    return Res::Wait;
}

// ---- reconcile -------------------------------------------------------------------------------------------------------------

Res PressSettings() {
    void* const menu = Menu();
    return Press(menu ? NS::DonorField(menu, L"button_Settings") : nullptr, "the pause menu's Settings button");
}

int g_settingsIdx = -1;   // the switcher's index while the game's Settings screen was up

Res WaitOffPage() {
    void* const menu = Menu();
    const auto idx = menu ? U::SwitcherIndex(NS::DonorField(menu, L"switcher_widgets")) : std::nullopt;
    if (!idx || *idx == Dev::PageIndex()) return Res::Wait;
    g_settingsIdx = *idx;
    return Res::Done;
}

// The player's way back: the Settings screen's own Back (ui_settings_C's button_exit, as the binds drill presses it), which the
// game answers by showing a page of its own with no word to our page.
Res PressSettingsBack() {
    return Press(NS::DonorField(ui::mod_settings::Screen(), L"button_exit"), "the Settings screen's Back button");
}

Res WaitBackFromSettings() {
    void* const menu = Menu();
    const auto idx = menu ? U::SwitcherIndex(NS::DonorField(menu, L"switcher_widgets")) : std::nullopt;
    if (!idx || *idx == g_settingsIdx) return Res::Wait;
    UE_LOGI("pause_players_drill: reconcile: the Settings screen's Back left the switcher on page %d (our page %d)", *idx,
            Dev::PageIndex());
    return Res::Done;
}

Res ReconcileJudge() {
    void* const menu = Menu();
    const auto idx = menu ? U::SwitcherIndex(NS::DonorField(menu, L"switcher_widgets")) : std::nullopt;
    if (!idx || *idx != Dev::PageIndex() || !Dev::PageShownNow()) {
        Fail("after Players, Settings, Players the switcher is not on the page");
        return Res::Wait;
    }
    Finish(RV::Outcome::Pass, "Players pressed again after the game's Settings showed the page");
    return Res::Wait;
}

// ---- resume ----------------------------------------------------------------------------------------------------------------

Res PickAndResume() {
    if (Press(Dev::CardButton(1), "a card") == Res::Wait) return Res::Wait;
    if (M::PickedNo() == 0) {
        Invalid("the card press picked nobody");
        return Res::Wait;
    }
    g_resume0 = Dev::Seen().resume;
    CallMenu(L"resume");
    return Res::Done;
}

Res ResumeJudge() {
    if (Dev::Seen().resume == g_resume0) return Res::Wait;
    if (Dev::PageShownNow() || M::PickedNo() != 0) {
        Fail("after the menu's resume the page is still shown or the pick stayed");
        return Res::Wait;
    }
    g_enter0 = Dev::Seen().enter;
    return Res::Done;
}

Res ReopenJudge() {
    if (Dev::Seen().enter == g_enter0) return Res::Wait;
    if (Dev::PageShownNow() || M::PickedNo() != 0) {
        Fail("the next open did not start clean");
        return Res::Wait;
    }
    Finish(RV::Outcome::Pass, "resume closed the page and dropped the pick; the next open started clean");
    return Res::Wait;
}

// ---- joinleave -------------------------------------------------------------------------------------------------------------

Res JoinLeaveFirst() {
    const int want = M::Count();
    if (CountOf(Dev::CountLine()) != want) {
        FinishF(RV::Outcome::Fail, "the count line reads '%d...' at the open, the model has %d rows",
                CountOf(Dev::CountLine()), want);
        return Res::Wait;
    }
    Dev::SetSynthetic(6);
    return Res::Done;
}

Res JoinLeaveJoined() {
    const int want = M::Count();
    if (CountOf(Dev::CountLine()) != want) {
        FinishF(RV::Outcome::Fail, "after three more rows joined the count line reads %d, the model has %d",
                CountOf(Dev::CountLine()), want);
        return Res::Wait;
    }
    return Res::Done;
}

Res JoinLeavePick() {
    if (Press(Dev::CardButton(3), "a card") == Res::Wait) return Res::Wait;
    if (M::PickedNo() == 0) {
        Invalid("the card press picked nobody");
        return Res::Wait;
    }
    Dev::SetSynthetic(0);
    return Res::Done;
}

Res JoinLeaveLeft() {
    if (M::PickedNo() != 0) {
        Fail("the picked row left and the pick stayed");
        return Res::Wait;
    }
    if (CountOf(Dev::CountLine()) != M::Count()) {
        Fail("after the rows left the count line did not follow");
        return Res::Wait;
    }
    Finish(RV::Outcome::Pass, "the count line and the pick followed rows joining and leaving");
    return Res::Wait;
}

// ---- clipboard -------------------------------------------------------------------------------------------------------------

// The clipboard's text (empty when it holds none), or nothing when the clipboard could not be opened: a busy clipboard is a read
// to try on the next frame, never an empty one. The drill reads it only to compare.
std::optional<std::wstring> ClipboardText() {
    std::wstring out;
    if (!::OpenClipboard(nullptr)) return std::nullopt;
    if (HANDLE h = ::GetClipboardData(CF_UNICODETEXT)) {
        if (const wchar_t* p = static_cast<const wchar_t*>(::GlobalLock(h))) {
            out = p;
            ::GlobalUnlock(h);
        }
    }
    ::CloseClipboard();
    return out;
}

bool HasFormat(const wchar_t* name) { return ::IsClipboardFormatAvailable(::RegisterClipboardFormatW(name)) != FALSE; }

Res PressCopy() { return Press(Dev::CopyButton(), "the Copy button"); }

Res CopyJudge() {
    std::wstring code;
    for (const char* p = kTestCode; *p; ++p) code += static_cast<wchar_t>(*p);
    const std::optional<std::wstring> text = ClipboardText();
    if (!text) return Res::Wait;
    if (*text != code) {
        Fail("after Copy the clipboard does not hold the code");
        return Res::Wait;
    }
    if (!HasFormat(CB::kFormatNoHistory) || !HasFormat(CB::kFormatNoCloud) || !HasFormat(CB::kFormatExcludeMonitor)) {
        Fail("the clipboard lacks one of the history, cloud or monitor exclusion formats");
        return Res::Wait;
    }
    return Res::Done;
}

Res WaitCleared() {
    if (CB::ClearsDone() == 0) return Res::Wait;
    const std::optional<std::wstring> text = ClipboardText();
    if (!text) return Res::Wait;
    if (!text->empty()) {
        Fail("the 60 s clear ran and the clipboard still holds text");
        return Res::Wait;
    }
    return Res::Done;
}

Res ChangeClipboard() {
    if (!::OpenClipboard(nullptr)) return Res::Wait;
    ::EmptyClipboard();
    const wchar_t* other = L"x";
    HGLOBAL h = ::GlobalAlloc(GMEM_MOVEABLE, 4);
    if (h) {
        if (auto* p = static_cast<wchar_t*>(::GlobalLock(h))) {
            ::wcscpy_s(p, 2, other);
            ::GlobalUnlock(h);
            ::SetClipboardData(CF_UNICODETEXT, h);
        }
    }
    ::CloseClipboard();
    return Res::Done;
}

Res WaitSkipped() {
    if (CB::ClearsSkipped() == 0) return Res::Wait;
    const std::optional<std::wstring> text = ClipboardText();
    if (!text) return Res::Wait;
    if (*text != L"x") {
        Fail("the clear ran over a clipboard the player had changed");
        return Res::Wait;
    }
    Finish(RV::Outcome::Pass, "Copy wrote the code with the exclusions, the 60 s clear emptied it, a changed clipboard was left alone");
    return Res::Wait;
}

// ---- listed ----------------------------------------------------------------------------------------------------------------

Res ListedStart() {
    g_baseListed = coop::host_state::ListedState();
    return Res::Done;
}
Res PressListed() { return Press(Dev::ListedButton(), "the listed toggle"); }
Res ListedFirst() {
    if (coop::host_state::ListedState() == g_baseListed) {
        Fail("the toggle was pressed and the listed state did not change");
        return Res::Wait;
    }
    return Res::Done;
}
Res ListedSecond() {
    if (coop::host_state::ListedState() != g_baseListed) {
        Fail("the second press did not restore the listed state");
        return Res::Wait;
    }
    Finish(RV::Outcome::Pass, "the toggle hid and re-listed the game");
    return Res::Wait;
}

// ---- highlight -------------------------------------------------------------------------------------------------------------
// The Players label follows Help & Info's blink at the game's own write (ui/pause_players/pause_players.cpp, OnTickerPost). The page tells the
// arm, in each followed change, the view it read in that same call; the arm judges the first kBlinkChanges of them and decides
// at the last, or at the first mismatch. The pause menu's own ticker is the clock: this arm counts changes, not time.

constexpr unsigned kBlinkChanges = 20;
constexpr uint64_t kBlinkBoundMs = 30000;   // the changes come about four a second; past this the arm says INVALID
unsigned g_blinkSeen = 0;
char     g_blinkBad[420] = {};
bool     g_blinkUnread = false;

bool Same4(const float* a, const float* b) { return a[0] == b[0] && a[1] == b[1] && a[2] == b[2] && a[3] == b[3]; }

// The four values and which differ, said in one line: a FAIL names the field, and a PASS shows what it compared.
void DescribeView(const Dev::HighlightView& v, char* line, size_t n) {
    const bool tint = Same4(v.ourTint, v.helpTint);
    const bool label = Same4(v.ourLabel, v.helpLabel) && v.ourRule == v.helpRule;
    std::snprintf(line, n,
                  "Help tint (%.2f %.2f %.2f %.2f) label (%.2f %.2f %.2f %.2f) rule %u; Players tint (%.2f %.2f %.2f %.2f) label (%.2f "
                  "%.2f %.2f %.2f) rule %u; differs: %s%s%s",
                  double(v.helpTint[0]), double(v.helpTint[1]), double(v.helpTint[2]), double(v.helpTint[3]), double(v.helpLabel[0]),
                  double(v.helpLabel[1]), double(v.helpLabel[2]), double(v.helpLabel[3]), unsigned(v.helpRule), double(v.ourTint[0]),
                  double(v.ourTint[1]), double(v.ourTint[2]), double(v.ourTint[3]), double(v.ourLabel[0]), double(v.ourLabel[1]),
                  double(v.ourLabel[2]), double(v.ourLabel[3]), unsigned(v.ourRule), tint ? "" : "tint ", label ? "" : "label",
                  tint && label ? "none" : "");
}

void OnBlink(const Dev::HighlightView& v) {
    if (g_blinkSeen >= kBlinkChanges || g_blinkBad[0] || g_blinkUnread) return;
    ++g_blinkSeen;
    if (!v.read) {
        g_blinkUnread = true;
        return;
    }
    if (Same4(v.ourTint, v.helpTint) && Same4(v.ourLabel, v.helpLabel) && v.ourRule == v.helpRule) return;
    char line[420];
    DescribeView(v, line, sizeof(line));
    std::snprintf(g_blinkBad, sizeof(g_blinkBad), "change %u: %s", g_blinkSeen, line);
}

Res HighlightArm() {
    g_blinkSeen = 0;
    g_blinkBad[0] = 0;
    g_blinkUnread = false;
    Dev::SetBlinkObserver(&OnBlink);
    return Res::Done;
}

void HighlightBound() {
    Dev::SetBlinkObserver(nullptr);
    UE_LOGW("pause_players_drill: highlight: %u of %u label changes came before the bound", g_blinkSeen, kBlinkChanges);
}

Res HighlightJudge() {
    if (g_blinkUnread) {
        Dev::SetBlinkObserver(nullptr);
        Invalid("the Players button, button_Help or one of the two labels could not be read at a change");
    } else if (g_blinkBad[0]) {
        Dev::SetBlinkObserver(nullptr);
        Fail(g_blinkBad);
    } else if (g_blinkSeen >= kBlinkChanges) {
        Dev::SetBlinkObserver(nullptr);
        FinishF(RV::Outcome::Pass, "the Players label and tint equalled Help & Info's at each of %u label changes", kBlinkChanges);
    }
    return Res::Wait;
}

// ---- ownmic ----------------------------------------------------------------------------------------------------------------
// The player's own row. Its microphone is the test tone's (voice.test_tone=1), so the arm needs no device; the tone goes away
// through voice_chat's own reopen, as on a machine with no microphone.

uint32_t g_reopens0 = 0;
uint64_t g_hintSeq0 = 0;

namespace VC = coop::voice_chat;

// The mute check's row as Slate holds it: shown (0) or collapsed (1); -1 when it did not read.
int MuteRowVisibility() {
    Dev::VolumeView v;
    Dev::VolumeViewNow(v);
    const std::optional<uint8_t> vis = v.muteBox ? U::WidgetVisibility(v.muteBox) : std::nullopt;
    return vis ? *vis : -1;
}

Res PickOwnCard() {
    const M::Entry* e = M::At(0);
    if (!e || !e->isLocal || !VC::Enabled() || !VC::MicrophoneOpen() || VC::Muted()) {
        Invalid("the first row is not the player's own with an open, unmuted microphone (voice.test_tone=1 opens one)");
        return Res::Wait;
    }
    if (Press(Dev::CardButton(0), "the player's own card") == Res::Wait) return Res::Wait;
    if (Dev::CardMic(0) != L"mic on") {
        Fail("the microphone is open and unmuted and the player's own card does not say 'mic on'");
        return Res::Wait;
    }
    if (const int vis = MuteRowVisibility(); vis != 0) {
        FinishF(RV::Outcome::Fail, "the own row is picked with an open microphone and its mute check is not shown (visibility %d)", vis);
        return Res::Wait;
    }
    return Res::Done;
}

Res PressOwnMute() { return Press(Dev::MuteButton(), "the mute check on the player's own row"); }

Res OwnMuted() {
    if (!VC::Muted() || Dev::CardMic(0) != L"mic muted") {
        FinishF(RV::Outcome::Fail, "Mute my microphone was pressed: muted=%d, and the card %s 'mic muted'", VC::Muted() ? 1 : 0,
                Dev::CardMic(0) == L"mic muted" ? "says" : "does not say");
        return Res::Wait;
    }
    return Res::Done;
}

Res OwnUnmuted() {
    if (VC::Muted() || Dev::CardMic(0) != L"mic on") {
        FinishF(RV::Outcome::Fail, "the second press: muted=%d, and the card %s 'mic on'", VC::Muted() ? 1 : 0,
                Dev::CardMic(0) == L"mic on" ? "says" : "does not say");
        return Res::Wait;
    }
    g_hintSeq0 = coop::hint_feed::NewestSeq();
    g_reopens0 = VC::Reopens();
    VC::DrillNoMicrophone(true);
    return Res::Done;
}

Res OwnMissing() {
    if (VC::Reopens() == g_reopens0) return Res::Wait;
    if (Dev::CardMic(0) != L"no microphone") {
        Fail("no microphone is open and the player's own card does not say 'no microphone'");
        return Res::Wait;
    }
    if (const int vis = MuteRowVisibility(); vis != 1) {
        FinishF(RV::Outcome::Fail, "no microphone is open and the mute check still stands on the own row (visibility %d)", vis);
        return Res::Wait;
    }
    return Res::Done;
}

Res OwnToldOnce() {
    if (coop::hint_feed::CountEmitted("No microphone found", g_hintSeq0) == 0) return Res::Wait;
    Finish(RV::Outcome::Pass, "the own card said mic on, muted by the page's check, on again, and no microphone; the hint feed told it");
    return Res::Wait;
}

const Step kOwnMic[] = {PP_PRE, PP_OPENPAGE,
    {"the own card to take a press", &PickOwnCard, kBoundMs}, {"the mute check to take a press", &PressOwnMute, kBoundMs},
    {"the mute to be judged", &OwnMuted, kBoundMs}, {"the mute check to take a second press", &PressOwnMute, kBoundMs},
    {"the second press to be judged", &OwnUnmuted, kBoundMs}, {"the devices to reopen without a microphone", &OwnMissing, kBoundMs},
    {"the hint feed's line", &OwnToldOnce, kBoundMs}};

// ---- port ------------------------------------------------------------------------------------------------------------------
// The line is read from its widget and must name the port the hosted session listens on, which the run sets off the default: on
// the default port a line with a fixed number would pass too.

unsigned LivePort() { return coop::host_code::Now().openPort; }

Res PortJudge() {
    const unsigned live = LivePort();
    if (live == 0 || live == coop::net::kDefaultPort) {
        Invalid("the session has no open port off the default, so the line proves nothing (host on an Open port with --port)");
        return Res::Wait;
    }
    const std::wstring line = Dev::PortLine();
    if (line != std::to_wstring(live) + L" (UDP)") {
        FinishF(RV::Outcome::Fail, "the page's port line reads '%ls' and the session listens on %u", line.c_str(), live);
        return Res::Wait;
    }
    ShotNow(L"pause-players-port.png");   // a picture for a person; the verdict is the line's text and the clipboard
    return Res::Done;
}

Res PressPortCopy() { return Press(Dev::PortCopyButton(), "the port's Copy button"); }

Res PortCopyJudge() {
    const std::optional<std::wstring> text = ClipboardText();
    if (!text) return Res::Wait;
    if (*text != std::to_wstring(LivePort())) {
        Fail("after the port's Copy the clipboard does not hold the port number alone");
        return Res::Wait;
    }
    FinishF(RV::Outcome::Pass, "the page read port %u and its Copy put the number alone on the clipboard", LivePort());
    return Res::Wait;
}

const Step kOpen[] = {PP_PRE, PP_OPENPAGE,
    {"the menu's resume", &OpenCallResume, kBoundMs}, {"the resume watch to fire", &OpenJudge, kBoundMs}};
const Step kPerf[] = {PP_PRE, PP_OPENPAGE, {"the cost samples", &PerfJudge, kBoundMs}};
const Step kStale[] = {PP_PRE, PP_OPENPAGE,
    {"a card to take a press", &PickCard, kBoundMs}, {"the list to scroll", &ScrollAway, kBoundMs},
    {"the Kick button to take a press", &PressKick, kBoundMs}, {"the host's reply to Kick", &StaleJudge, kBoundMs}};
const Step kArm[] = {PP_PRE, PP_OPENPAGE,
    {"a card to take a press", &PickCardOne, kBoundMs}, {"the Ban button to take a press", &PressArm, kBoundMs, "5"},
    {"the first press to arm", &ArmFirstJudge, kBoundMs, "5"}, {"the arm to survive a ping change", &ArmKeptJudge, kBoundMs, "5"},
    {"the Ban button to take a second press", &PressArm, kBoundMs, "5"},
    {"the host's reply to the second press", &ArmSecondJudge, kBoundMs, "5"}};
const Step kArmCrem[] = {PP_PRE, PP_OPENPAGE,
    {"a card to take a press", &PickCardOne, kBoundMs}, {"the crematorium button to take a press", &PressArm, kBoundMs, "3"},
    {"the first press to arm", &ArmFirstJudge, kBoundMs, "3"}, {"the arm to survive a ping change", &ArmKeptJudge, kBoundMs, "3"},
    {"the crematorium button to take a second press", &PressArm, kBoundMs, "3"},
    {"the host's reply to the second press", &ArmSecondJudge, kBoundMs, "3"}};
const Step kReconcile[] = {PP_PRE, PP_OPENPAGE,
    {"the Settings button to take a press", &PressSettings, kBoundMs}, {"the switcher to leave the page", &WaitOffPage, kBoundMs},
    {"the Settings screen's Back to take a press", &PressSettingsBack, kBoundMs},
    {"the switcher to leave the Settings screen", &WaitBackFromSettings, kBoundMs},
    {"the Players button to take a press", &PressPlayers, kBoundMs}, {"the page to be shown again", &ReconcileJudge, kBoundMs}};
const Step kResume[] = {PP_PRE, PP_OPENPAGE,
    {"a card press and the menu's resume", &PickAndResume, kBoundMs}, {"the resume watch to fire", &ResumeJudge, kBoundMs},
    {"the Escape event", &Escape, kBoundMs}, {"the next enterPause", &ReopenJudge, kBoundMs}};
const Step kJoinLeave[] = {PP_PRE, PP_OPENPAGE,
    {"the count line at the open", &JoinLeaveFirst, kBoundMs}, {"the count line after the join", &JoinLeaveJoined, kBoundMs},
    {"a card to take a press", &JoinLeavePick, kBoundMs}, {"the rows to leave", &JoinLeaveLeft, kBoundMs}};
const Step kClipboard[] = {PP_PRE, PP_OPENPAGE,
    {"Copy to take a press", &PressCopy, kBoundMs}, {"the clipboard read-back", &CopyJudge, kBoundMs},
    {"the 60 s clear", &WaitCleared, kClearBoundMs}, {"Copy to take a second press", &PressCopy, kBoundMs},
    {"the clipboard to be changed", &ChangeClipboard, kBoundMs}, {"the clear to be skipped", &WaitSkipped, kClearBoundMs}};
const Step kListed[] = {PP_PRE, PP_OPENPAGE,
    {"the listed state to be read", &ListedStart, kBoundMs}, {"the toggle to take a press", &PressListed, kBoundMs},
    {"the first toggle to be judged", &ListedFirst, kBoundMs}, {"the toggle to take a second press", &PressListed, kBoundMs},
    {"the second toggle to be judged", &ListedSecond, kBoundMs}};
const Step kHighlight[] = {PP_PRE, {"the label observer", &HighlightArm, kBoundMs},
    {"20 changes of Help & Info's label colour", &HighlightJudge, kBlinkBoundMs, nullptr, false, &HighlightBound}};

const Step kPort[] = {PP_PRE, PP_OPENPAGE,
    {"the port line to be judged", &PortJudge, kBoundMs}, {"the port's Copy to take a press", &PressPortCopy, kBoundMs},
    {"the port on the clipboard", &PortCopyJudge, kBoundMs}};

struct Arm {
    const char* name;
    const Step* steps;
    size_t count;
};
#define ARM(n, a) {n, a, sizeof(a) / sizeof(a[0])}
// armkeep is armtwice's script: its red re-adds the drop of an arm at a change of the picked row, which only the ping step sees.
const Arm kArms[] = {ARM("open", kOpen), ARM("perf", kPerf), ARM("stale", kStale), ARM("armtwice", kArm), ARM("armkeep", kArm),
                     ARM("armtwice_crem", kArmCrem),
                     ARM("reconcile", kReconcile), ARM("resume", kResume), ARM("joinleave", kJoinLeave),
                     ARM("clipboard", kClipboard), ARM("listed", kListed), ARM("highlight", kHighlight), ARM("ownmic", kOwnMic),
                     ARM("port", kPort)};

}  // namespace

Script SoloScript(const std::string& arm) {
    for (const Arm& a : kArms)
        if (arm == a.name) return {a.steps, a.count};
    return {};
}

}  // namespace coop::dev::pause_players_drill::detail
