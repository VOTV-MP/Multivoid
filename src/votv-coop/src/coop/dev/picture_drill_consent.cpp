// coop/dev/picture_drill_consent.cpp -- the client's half of the consent arms (several, later, click, remember, nothing, kept,
// no): what a yes to the offer window lets be downloaded. The host paints three pieces before the client joins (nothing:
// none) and hangs a fourth when the client says kHang. The client reads the window the policy armed, answers it through
// offer_prompt::PostAnswer, the call the dialog's click makes (remember then clicks the reopened window itself, with posted
// clicks), and judges the asks, the held pictures, the hint row and the Players page's count. Every verdict is said at an
// event; a bound only says INVALID. A picture asked for past what an answer covered is a FAIL wherever it happens. See
// coop/dev/picture_drill.h.

#include "picture_drill_detail.h"

#include "coop/content_policy/offer.h"
#include "coop/content_policy/offer_prompt.h"
#include "coop/content_policy/policy.h"
#include "coop/content_policy/server_memory.h"
#include "coop/content_store/content_store.h"
#include "coop/custom_picture/custom_picture_dev.h"
#include "coop/dev/drill_cursor.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/session.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/umg_build.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/content_offer_dialog.h"
#include "ui/native_dialog.h"
#include "ui/native_pointer.h"

#include <optional>
#include <string>

namespace coop::dev::picture_drill::detail {

namespace CP  = coop::content_policy;
namespace OF  = coop::content_policy::offer;
namespace OP  = coop::content_policy::offer_prompt;
namespace SM  = coop::content_policy::server_memory;
namespace CPD = coop::custom_picture::dev;
namespace CS  = coop::content_store;
namespace DM  = coop::dev::drill_marker;
namespace ND  = ui::native_dialog;

namespace {

enum class S { Start, Rows, Chance, Window, NewRow, Settle, FirstThree, Kept, Line, Reopened, Fourth,
               Keep, Rechecked, Untick, Withdraw, Withdrawn, Forget, Done };

S             g_s = S::Start;
uint64_t      g_at = 0;
OP::Snapshot  g_snap;          // click: the window as it stood before the later file
uint32_t      g_agreed = 0;    // the most Wants this client's answers cover
int           g_ticks = 0;     // ticks counted past an event, for what a later tick would have done
bool          g_clicking = false;   // a posted press is under way

constexpr uint8_t kList = static_cast<uint8_t>(ue_wrap::main_gamemode_pictures::List::PicsH);
constexpr size_t  kPicturesAt = static_cast<size_t>(CP::Kind::Pictures);
constexpr size_t  kRememberCheck = 1;   // the box follows the offered kinds' ticks, and this host offers pictures alone

void Go(S s) {
    g_s = s;
    g_at = Now();
    g_ticks = 0;
    g_clicking = false;
}

void Late(const char* why) {
    if (Now() - g_at > kBoundMs) Invalid("%s", why);
}

bool RowHere(int n) {
    CPD::Row r;
    return FixtureRow(kList, n, r);
}

bool HeldFirst(int count) {
    CPD::Row r;
    for (int n = 0; n < count; ++n)
        if (!FixtureRow(kList, n, r) || !CPD::Held(r.id)) return false;
    return true;
}

// The window the policy armed, once its dialog is on screen.
bool Window(OP::Snapshot& snap) { return ND::IsShown() && OP::Read(snap) && snap.present[kPicturesAt]; }

bool Listed(const OP::Snapshot& snap, uint32_t count, std::optional<uint32_t> onDisk) {
    const OF::Listing& l = snap.entry[kPicturesAt].listing;
    Fact("the window lists %u file(s), %llu byte(s) to download, %u on this PC", l.count,
         static_cast<unsigned long long>(l.bytes), l.onDisk);
    if (l.count != count) {
        Fail("the window listed %u of %u", l.count, count);
        return false;
    }
    if (onDisk && (l.onDisk != *onDisk || (*onDisk != count && l.bytes == 0))) {
        Fail("the window says %u on this PC and %llu byte(s) to download, expected %u on this PC", l.onDisk,
             static_cast<unsigned long long>(l.bytes), *onDisk);
        return false;
    }
    return true;
}

// Whether the dialog's Download button reads `msgid`.
bool ConfirmReads(const char* msgid) {
    void* const button = ND::ButtonWidget(ND::Role::Confirm);
    void* const text = button ? ue_wrap::umg::ChildAt(button, 0) : nullptr;
    std::wstring said;
    if (!text || !ui::mod_settings::calls::GetText(text, L"TextBlock", L"GetText", said)) {
        Invalid("the dialog's Download label could not be read");
        return false;
    }
    if (coop::text::ToUtf8(said) == l10n::T(msgid)) return true;
    Fail("the dialog's button reads '%s', expected '%s'", coop::text::ToUtf8(said).c_str(), l10n::T(msgid));
    return false;
}

// The click of a window whose ticks were left where they started, with the Remember box ending at `remember`. PostAnswer
// tells no listener, so the dialog the player's click would have shut is shut here.
void Answer(const OP::Snapshot& snap, SM::Answer answer, bool remember) {
    CP::answer_rule::Click click;
    click.button = answer == SM::Answer::Yes ? CP::answer_rule::Button::Download : CP::answer_rule::Button::NotNow;
    for (size_t i = 0; i < CP::kKindCount; ++i)
        if (snap.present[i]) click.kind[i] = {answer, false};
    click.remember = remember;
    click.rememberMoved = remember != OP::RememberStarts(snap);
    OP::PostAnswer(snap, click);
    ND::Close();
}

void Hang(coop::net::Session& s) { DM::Send(s, DM::Tag::kPicture, kHang); }

// The line the dialog logged for the click just made. False, the verdict said, when it is another.
bool LineIs(const char* expected) {
    const std::string said = ui::content_offer_dialog::TakeAnswerLine();
    if (said == expected) return true;
    Fail("the window logged '%s', expected '%s'", said.c_str(), expected);
    return false;
}

// A posted click on a widget of the window up now, begun once it takes clicks. True once the click was handled to its end.
bool Click(void* widget, const char* what) {
    if (!g_clicking) {
        if (!ND::IsShown() || !ND::TakesClicks()) {
            Late("the window never took a click");
            return false;
        }
        PressBegin();
        g_clicking = true;
    }
    if (!Press(widget, what)) {
        Late("a click on the window was never handled");
        return false;
    }
    g_clicking = false;
    return true;
}

// The client that came back after its answer without Remember.
bool Again() { return CurrentArm() == Arm::Remember && Life() == 2; }

void OnStart(coop::net::Session& s) {
    if (!RuleOn()) return;
    if (CP::CurrentMode() != CP::Mode::Ask)
        return Invalid("the client's content.custom is not ask (run with --client-config content.custom=ask)");
    if (CurrentArm() == Arm::Remember && !coop::dev::drill_cursor::Installed())
        return Invalid("the remember arm clicks the window: run the client with drill_cursor=1");
    if (SM::Remembered(CP::HostKey(), CP::Kind::Pictures) != SM::Answer::Unasked) {
        if (Again()) return Fail("this server is still remembered after a Download with Remember unticked");
        CP::ForgetRemembered();
        return Invalid("this PC remembered an answer for the host from an earlier run; it is forgotten now, run again");
    }
    DM::Send(s, DM::Tag::kPicture, kReady);
    Fact("joined -- told the host");
    Go(CurrentArm() == Arm::Nothing ? S::Chance : S::Rows);
}

// The host's first row is in. several and later hold two of the host's encodes until this word, and a pick goes to the front
// of its encode queue, so the row that comes first may be any of the three.
void OnRows(coop::net::Session& s) {
    const bool held = CurrentArm() == Arm::Several || CurrentArm() == Arm::Later;
    const bool here = held ? RowHere(0) || RowHere(1) || RowHere(2) : RowHere(0);
    if (!(CurrentArm() == Arm::Kept && Life() == 2) && !here) return Late("no row of the host's picture came");
    if (held) DM::Send(s, DM::Tag::kPicture, kRowSeen);
    Go(S::Window);
}

void OnWindow(coop::net::Session& s) {
    OP::Snapshot snap;
    if (!Window(snap)) return Late("the offer window never showed");
    const Arm arm = CurrentArm();
    const bool back = arm == Arm::Kept && Life() == 2;
    // The client's first window has nothing on this PC, so its store must hold none of an earlier run's (content.keep=off). The
    // first life of kept is the one that fills the store, so what it holds already does not matter there.
    const uint32_t stored = snap.entry[kPicturesAt].listing.onDisk;
    if (arm != Arm::Kept && stored != 0)
        return Invalid("this PC already holds %u of the drill's pictures (run with --client-config content.keep=off)", stored);
    std::optional<uint32_t> onDisk;
    if (arm != Arm::Kept || back) onDisk = back ? fixture::kPerList : 0;
    if (!Listed(snap, Again() ? fixture::kPerList + 1 : fixture::kPerList, onDisk)) return;
    if (back && !ConfirmReads("Show")) return;
    if (Again()) {
        if (CP::DownloadsOf(CP::Kind::Pictures) != CP::Downloads::None || CPD::HeldCount() != 0)
            return Fail("a picture may be downloaded or is held before the window was answered");
        g_agreed = fixture::kPerList + 1;
        Answer(snap, SM::Answer::Yes, true);
        return Go(S::Forget);
    }
    if (arm == Arm::Click) {
        g_snap = snap;
        Hang(s);
        return Go(S::NewRow);
    }
    if (arm == Arm::No) {
        Answer(snap, SM::Answer::No, false);
        Hang(s);
        return Go(S::NewRow);
    }
    g_agreed = back ? 0 : arm == Arm::Remember ? fixture::kPerList + 1 : fixture::kPerList;
    Answer(snap, SM::Answer::Yes, arm == Arm::Remember);
    Go(S::FirstThree);
}

void OnFirstThree(coop::net::Session& s) {
    if (!HeldFirst(fixture::kPerList)) return Late("the three listed pictures were never held");
    Fact("the three are held: %u Want(s) sent", CPD::WantsSent());
    switch (CurrentArm()) {
    case Arm::Several:
        if (CPD::WantsSent() != fixture::kPerList) return Fail("%u Want(s) for three pictures", CPD::WantsSent());
        return Pass("the window listed the three files the host names, and a yes to it asked for and held the three");
    case Arm::Later:
        Hang(s);
        return Go(S::Line);
    case Arm::Click: {
        CPD::Row r;
        if (!FixtureRow(kList, fixture::kPerList, r) || CPD::Held(r.id))
            return Fail("the file named between the window and the click was downloaded");
        const uint32_t pending = OF::Button().pending;
        if (pending != 1) return Fail("the Players page counts %u file(s) waiting, not 1", pending);
        return Pass("a file named between the window's list and the click was not asked for, and waits for a yes");
    }
    case Arm::Remember:
        Hang(s);
        return Go(S::Fourth);
    case Arm::Kept:
        if (Life() == 1) return Go(S::Kept);
        if (CPD::WantsSent() != 0) return Fail("%u Want(s) for files this PC holds", CPD::WantsSent());
        return Pass("every file is on this PC: the window said so, Show asked for nothing and the three are held");
    default: return;
    }
}

// The hint row for the fourth file, which no window covers.
void OnLine() {
    const uint32_t lines = OF::ReadCounts().lines;
    if (lines == 0) return Late("no hint row was said for the later file");
    if (++g_ticks < 3) return;   // a second row for the one file would have been said by now
    if (lines != 1) return Fail("%u hint rows were said for one later file", lines);
    const uint32_t pending = OF::Button().pending;
    Fact("the hint row is said: %zu ask(s) out, %zu waiting, %u Want(s) sent, the Players page counts %u", CPD::Outstanding(),
         CPD::Waiting(), CPD::WantsSent(), pending);
    if (!RowHere(fixture::kPerList) || pending != 1) return Fail("the Players page counts %u file(s) waiting, not 1", pending);
    if (CurrentArm() == Arm::Nothing) {
        if (OP::IsOpen() || OF::ReadCounts().armed != 0) return Fail("a window opened for a file named after the join");
        if (CPD::WantsSent() != 0) return Fail("a picture nobody agreed to was asked for");
        return Pass("a host with no picture opens no window, and the first one hung later is one hint row");
    }
    if (CPD::Outstanding() != 0 || CPD::Waiting() < 1) return Fail("the later file is not parked with every ask ended");
    if (!OF::Reopen()) return Fail("the Players page's button opens no window");
    Go(S::Reopened);
}

void OnReopened() {
    OP::Snapshot snap;
    if (!Window(snap)) return Late("the window opened again never showed");
    const int32_t count = fixture::kPerList + 1;
    if (CurrentArm() == Arm::Later) {
        if (!Listed(snap, count, fixture::kPerList)) return;
        g_agreed = count;
        Answer(snap, SM::Answer::Yes, false);
        return Go(S::Fourth);
    }
    if (!Listed(snap, count, count)) return;
    const bool ticked = ND::CheckOn(kRememberCheck);
    if (!snap.entry[kPicturesAt].keptYes || !ticked)
        return Fail("the Remember box is not ticked on the window opened again after a yes with Remember");
    Go(S::Keep);
}

void OnFourth() {
    if (!HeldFirst(fixture::kPerList + 1)) return Late("the fourth picture was never held");
    if (CurrentArm() == Arm::Later) {
        if (OF::ReadCounts().lines != 1) return Fail("%u hint rows were said for one later file", OF::ReadCounts().lines);
        return Pass("a file named after the yes waited, was counted on the button and came only at the second Download");
    }
    Fact("the fourth is held: %u Want(s) sent, %u hint row(s)", CPD::WantsSent(), OF::ReadCounts().lines);
    if (OF::ReadCounts().lines != 0) return Fail("a hint row was said though the yes covers later files");
    if (!OF::Reopen()) return Fail("the Players page's button opens no window");
    Go(S::Reopened);
}

// remember's clicks on the reopened window: Download keeps the yes; then the box unticked and Download, which takes it back.
void OnRechecked() {
    if (++g_ticks < 3) return;   // the click's answer is applied by a posted task
    if (!CP::LastingYes(CP::Kind::Pictures) || CP::DownloadsOf(CP::Kind::Pictures) != CP::Downloads::All ||
        SM::Remembered(CP::HostKey(), CP::Kind::Pictures) != SM::Answer::Yes)
        return Fail("Download on the window with the box ticked did not keep the yes to later files");
    if (!OF::Reopen()) return Fail("the Players page's button opens no window");
    Go(S::Untick);
}

void OnUntick() {
    if (!g_clicking && ND::IsShown() && !ND::CheckOn(kRememberCheck))
        return Fail("the Remember box is not ticked on the window opened after a Download that kept it");
    if (!Click(ND::CheckWidget(kRememberCheck), "the window's Remember box")) return;
    if (ND::CheckOn(kRememberCheck)) return Fail("a click on the Remember box did not untick it");
    Go(S::Withdraw);
}

void OnWithdrawn(coop::net::Session& s) {
    if (++g_ticks < 3) return;
    if (SM::Remembered(CP::HostKey(), CP::Kind::Pictures) != SM::Answer::Unasked)
        return Fail("Download with Remember unticked left this server's yes remembered");
    if (CP::DownloadsOf(CP::Kind::Pictures) != CP::Downloads::Listed)
        return Fail("Download with Remember unticked did not narrow the yes to the listed files");
    DM::Send(s, DM::Tag::kPicture, kKept);
    ui::native_pointer::Release();
    Fact("the kept yes is taken back");
    UE_LOGI("rig: MARK picture-kept");
    Go(S::Done);
}

// The second life of remember: Forget while a yes to later files is in force leaves a yes to the listed ones.
void OnForget() {
    if (++g_ticks < 3) return;   // the answer is applied by a posted task
    if (!CP::LastingYes(CP::Kind::Pictures) || CP::DownloadsOf(CP::Kind::Pictures) != CP::Downloads::All)
        return Fail("a yes with Remember does not cover later files");
    CP::ForgetRemembered();
    if (SM::Remembered(CP::HostKey(), CP::Kind::Pictures) != SM::Answer::Unasked ||
        CP::DownloadsOf(CP::Kind::Pictures) != CP::Downloads::Listed)
        return Fail("after a Forget the yes still covers files named later");
    Pass("after a Download with Remember unticked the next join showed the window again, nothing was asked or held before an "
         "answer, and a Forget narrowed the new yes to the listed files");
}

// The first life of kept: the three files stand in the store and nothing is left to write.
void OnKept(coop::net::Session& s) {
    CPD::Row r;
    bool kept = CS::Current().writes == 0;
    for (int n = 0; kept && n < fixture::kPerList; ++n)
        kept = FixtureRow(kList, n, r) && !CS::KeptFile(r.id).empty();
    if (!kept) return Late("the store never kept the three pictures");
    DM::Send(s, DM::Tag::kPicture, kKept);
    Fact("the store keeps the three pictures");
    UE_LOGI("rig: MARK picture-kept");
    Go(S::Done);
}

}  // namespace

void ConsentClientTick(coop::net::Session& s) {
    if (CPD::WantsSent() > g_agreed) return Fail("a picture nobody agreed to was asked for");
    switch (g_s) {
    case S::Start: return OnStart(s);
    case S::Rows: return OnRows(s);
    case S::Chance:
        if (!OF::ReadCounts().chanceSpent) return Late("the window's chance was never spent on a host with no picture");
        if (OP::IsOpen() || OF::ReadCounts().armed != 0) return Fail("a window opened for a host with no picture");
        Hang(s);
        return Go(S::Line);
    case S::Window: return OnWindow(s);
    case S::NewRow:
        if (!RowHere(fixture::kPerList)) return Late("the fourth file was never named");
        if (CurrentArm() == Arm::No) return Go(S::Settle);
        g_agreed = fixture::kPerList;
        Answer(g_snap, SM::Answer::Yes, false);
        return Go(S::FirstThree);
    case S::Settle:
        // Two more ticks after the row: the fetch and the offer have both looked at it.
        if (++g_ticks < 3) return;
        if (OF::ReadCounts().lines != 0) return Fail("a hint row was said for a kind answered Not now");
        if (CPD::HeldCount() != 0) return Fail("a picture is held after Not now");
        if (OP::IsOpen()) return Fail("a window opened after Not now");
        return Pass("Not now: nothing was asked, held or said about a later file");
    case S::FirstThree: return OnFirstThree(s);
    case S::Kept: return OnKept(s);
    case S::Line: return OnLine();
    case S::Reopened: return OnReopened();
    case S::Fourth: return OnFourth();
    case S::Keep:
        if (!Click(ND::ButtonWidget(ND::Role::Confirm), "the window's Download")) return;
        if (ND::IsOpen("content_offer")) return Fail("a click on Download left the window open");
        if (!LineIs("content_offer: answered by Download: pictures tick=1 moved=0, remember=1 moved=0")) return;
        return Go(S::Rechecked);
    case S::Rechecked: return OnRechecked();
    case S::Untick: return OnUntick();
    case S::Withdraw:
        if (!Click(ND::ButtonWidget(ND::Role::Confirm), "Download with Remember unticked")) return;
        if (ND::IsOpen("content_offer")) return Fail("a click on Download left the window open");
        if (!LineIs("content_offer: answered by Download: pictures tick=1 moved=0, remember=0 moved=1")) return;
        return Go(S::Withdrawn);
    case S::Withdrawn: return OnWithdrawn(s);
    case S::Forget: return OnForget();
    case S::Done: return;
    }
}

// The verdict's end: the pointer is given back, and what the remember arm wrote of this host is not left for the next run.
void ConsentEnd() {
    ui::native_pointer::Release();
    CP::ForgetRemembered();
}

}  // namespace coop::dev::picture_drill::detail
