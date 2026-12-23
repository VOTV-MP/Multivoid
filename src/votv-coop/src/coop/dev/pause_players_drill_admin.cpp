// coop/dev/pause_players_drill_admin.cpp -- the Players page drill's two-player arm of the host's tools, `admin`: the
// guest's layout, the two buttons for everyone, the ban window and its double clicks, the guest's end notice and the
// lists. See coop/dev/pause_players_drill.h.
//
// The guest's last word is handed over in the peers' shared folder (VOTVCOOP_CAN_DIR): a banned guest hears no chat. The
// host waits for it before its own checks, and on a failure takes the ban back before the guest says its FAIL, so the
// run that ends on that line leaves no ban behind.

#include "pause_players_drill_detail.h"

#include "coop/dev/game_window.h"
#include "coop/dev/restore_vitals.h"
#include "coop/moderation/ban_list.h"
#include "coop/moderation/moderation.h"
#include "coop/session/teleport_client.h"
#include "harness/autotest/peer_signal.h"
#include "l10n/l10n.h"
#include "ui/moderation_window.h"
#include "ui/native_dialog.h"
#include "ui/native_keys.h"
#include "ui/native_pointer.h"
#include "ui/pause_players/pause_players_dev.h"
#include "ui/pause_players/pause_players_model.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"

#include <windows.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace coop::dev::pause_players_drill::detail {
namespace {

namespace BW     = ui::moderation_window;
namespace Dev    = ui::pause_players::dev;
namespace GT     = ue_wrap::game_thread;
namespace GW     = coop::dev::game_window;
namespace M      = ui::pause_players::model;
namespace ND     = ui::native_dialog;
namespace NK     = ui::native_keys;
namespace PC     = coop::dev::posted_click;
namespace RV     = coop::rig_verdict;
namespace RVit   = coop::dev::restore_vitals;
namespace Signal = harness::autotest::peer_signal;
namespace U      = ue_wrap::umg;


// What the drill expects the page to say, looked up as the page looks it up (named, so no catalogue reference is added).
constexpr const char* kYouBanned = "You banned %s.";
constexpr const char* kUnknownAddress = "Their address is not known here, so only their player id is refused.";

constexpr const char* kGuestReady = "[PPD] admin guest ready";
constexpr const char* kGuestGot = "[PPD] admin guest received";
constexpr const char* kSigGuest = "pp-admin-guest";       // the guest's word: "ok" or "fail"
constexpr const char* kSigCleaned = "pp-admin-cleaned";   // the host has taken the ban back

constexpr int kBandBan = 5;
constexpr int kBandButtons = 8;   // past the band's last, which reads null

bool        g_signal = false;          // the shared folder is there
bool        g_sent = false;            // a command, a key or the typed text has gone out
std::string g_guestId;                 // host: the guest's proved id
std::string g_guestNick;
unsigned    g_ignored0 = 0;            // the window's ignored clicks before the second press
uint32_t    g_shownMs = 0;             // when the window showed
uint32_t    g_pressEndMs = 0;          // when the second press ended
uint32_t    g_keys0 = 0;               // Escape and Enter presses seen before the posted one
uint64_t    g_keyDrain = 0;            // the drain the posted Escape was seen in
uint64_t    g_tpBase = 0;              // guest: the teleport orders applied before the host's button
bool        g_restored = false;        // guest: the RestoreVitals arrived
std::string g_why;                     // guest: what was wrong with the notice, empty for nothing
PC::Aim     g_second;                  // the second press on that point
uint32_t    g_tails0 = 0;              // the closing tails taken before the double click on Back
unsigned    g_handled0 = 0;            // the page buttons' handlers run before it
std::wstring g_reply0;                 // the reply line before it

// ---- the arm's first step ---------------------------------------------------------------------------------------------

// The two-player arms run without mp.py's --done-marker, which would end the run at the guest's stopped session: the
// drill's own verdict line ends it.
Res AdminBegin() {
    if (!Signal::Begin("pause-players-admin")) {   // it has said INVALID itself
        EndQuiet("the peers have no shared folder");
        return Res::Wait;
    }
    g_signal = true;
    if (g_host) {
        BW::DevDropReason(g_red);
        NK::DevStopTakingClosingTails(Dev::Red("admin_tail"));
    }
    return Res::Done;
}

// ---- admin: the guest -------------------------------------------------------------------------------------------------

Res GuestLayout() {
    Dev::Parts p;
    Dev::PartsNow(p);
    Rect panel, list;
    if (!ReadRect(p.panel, panel) || !ReadRect(p.list, list) || !Settled({panel, list})) return Res::Wait;
    LogRect("panel", panel);
    LogRect("list", list);
    if (p.strip || !Near(panel.h, 700.f) || !Near(list.h, 448.f)) {
        FinishF(RV::Outcome::Fail, "the guest's layout: tab strip %d, panel %.1f high, list %.1f high", p.strip ? 1 : 0,
                panel.h, list.h);
        return Res::Wait;
    }
    return Res::Done;
}

void OnGuestRestore() { g_restored = true; }

Res GuestWatch() {
    g_restored = false;
    g_tpBase = coop::teleport_client::HostOrdersApplied();
    RVit::DevSetReceivedObserver(&OnGuestRestore);
    return Res::Done;
}

Res GuestOrders() {
    if (!g_restored || coop::teleport_client::HostOrdersApplied() <= g_tpBase) return Res::Wait;
    RVit::DevSetReceivedObserver(nullptr);
    UE_LOGI("pause_players_drill: admin: the host's teleport and RestoreVitals both arrived");
    return Res::Done;
}

void GuestOrdersWhy() {
    UE_LOGW("pause_players_drill: admin: at the bound: RestoreVitals arrived %d, teleport orders applied %llu past the start",
            g_restored ? 1 : 0, static_cast<unsigned long long>(coop::teleport_client::HostOrdersApplied() - g_tpBase));
}

// The end notice of a ban: its code, and the typed reason as a line of its own.
Res NoticeJudge() {
    if (!ND::IsShown() || !ND::IsOpen("end_reason")) return Res::Wait;
    bool coded = false, banned = false, reason = false;
    std::string all;
    for (const std::string& line : ND::BodyTexts()) {
        coded = coded || line.find("MV-") != std::string::npos;
        banned = banned || line.find("MV-H19") != std::string::npos;
        reason = reason || line == kBanReason;
        all += " | " + line;
    }
    if (!coded) return Res::Wait;
    UE_LOGI("pause_players_drill: admin: the end notice reads%s", all.c_str());
    g_why.clear();
    if (!banned) g_why = "the end notice is not the ban's" + all;
    else if (!reason) g_why = "the end notice does not hold the typed reason" + all;
    return Res::Done;
}

Res NoticeShot() {
    ShotNow(L"pause-players-admin-notice.png");
    return Res::Done;
}

Res GuestReport() {
    Signal::Mark(kSigGuest, g_why.empty() ? "ok" : "fail");
    if (g_why.empty()) {
        EndQuiet("the end notice was right; the host says the verdict");
        return Res::Wait;
    }
    return Res::Done;
}

Res GuestFail() {
    std::string word;
    if (!Signal::Peek(kSigCleaned, word)) return Res::Wait;
    Fail(g_why.c_str());
    return Res::Wait;
}

const Step kAdminGuest[] = {
    PP_PRE,
    {"the shared folder", &AdminBegin, kBoundMs},
    PP_OPENPAGE,
    {"the guest's page to be laid out", &GuestLayout, kBoundMs},
    {"the receivers to be watched", &GuestWatch, kBoundMs},
    {"its line to be said", &Say, kBoundMs, kGuestReady},
    {"the host's two orders to arrive", &GuestOrders, kPeerBoundMs, nullptr, true, &GuestOrdersWhy},
    {"its line to be said", &Say, kBoundMs, kGuestGot, true},
    {"the ban's end notice", &NoticeJudge, kPeerBoundMs, nullptr, true},
    {"the picture of the notice", &NoticeShot, kBoundMs, nullptr, true},
    {"the result to be handed over", &GuestReport, kBoundMs, nullptr, true},
    {"the host to take the ban back", &GuestFail, kPeerBoundMs, nullptr, true},
};

// ---- admin: the host --------------------------------------------------------------------------------------------------

const M::Entry* GuestRow() {
    const M::Entry* e = M::At(1);
    return (e && !e->isLocal && !e->synthetic && e->slot == 1 && e->worldReady) ? e : nullptr;
}

Res WaitGuestRow() { return GuestRow() ? Res::Done : Res::Wait; }

// With the guest's row up, both buttons for everyone take a press.
Res EveryoneEnabled() {
    bool on[2] = {};
    for (int i = 0; i < 2; ++i) {
        void* const b = Dev::EveryoneButton(i);
        on[i] = b && U::WidgetIsEnabled(b).value_or(false);
    }
    if (!on[0] || !on[1]) {
        FinishF(RV::Outcome::Fail, "with a guest in the session, Bring everyone here is enabled %d and Restore everyone's "
                                   "vitals %d",
                on[0] ? 1 : 0, on[1] ? 1 : 0);
        return Res::Wait;
    }
    return Res::Done;
}

Res PressBringAll() { return PressKept(Dev::EveryoneButton(0), "Bring everyone here"); }
Res PressRestoreAll() { return PressKept(Dev::EveryoneButton(1), "Restore everyone's vitals"); }

Res PickGuest() {
    const M::Entry* const e = GuestRow();
    if (!e) return Res::Wait;
    if (PressKept(Dev::CardButton(1), "the guest's card") == Res::Wait) return Res::Wait;
    if (M::PickedNo() != e->playerNo) {
        Fail("the press on the guest's card did not pick the guest");
        return Res::Wait;
    }
    g_guestId = coop::moderation::ProvedIdOf(e->slot, e->playerNo);
    g_guestNick = e->nick;
    if (g_guestId.empty()) {
        Invalid("the guest's proved id could not be read");
        return Res::Wait;
    }
    return Res::Done;
}

// A picture shows what the last frame drew, so what a step has just changed is given three frames to be laid out and drawn.
Res ShotDrawn(const wchar_t* file) {
    static int sFrames = 0;
    if (++sFrames < 4) return Res::Wait;
    sFrames = 0;
    ShotNow(file);
    return Res::Done;
}

Res ShotPage() { return ShotDrawn(L"pause-players-admin-page.png"); }
Res ShotTyped() { return ShotDrawn(L"pause-players-admin-typed.png"); }

Res PressBandBan() { return PressKept(Dev::BandButton(kBandBan), "the Ban button under the list"); }

// The second press of a double click: posted at the window's Ban button as soon as the window is there.
Res SecondPress() {
    BW::DevParts p;
    if (!Keeping()) {
        if (!BW::DevRead(p)) {
            Fail("the Ban press did not open the ban window");
            return Res::Wait;
        }
        g_shownMs = p.shownMs;
        g_ignored0 = BW::DevIgnoredClicks();
    }
    if (PressKept(p.confirmButton, "the window's Ban button, second press") == Res::Wait) return Res::Wait;
    g_pressEndMs = static_cast<uint32_t>(::GetTickCount());
    return Res::Done;
}

Res EarlyJudge() {
    BW::DevParts p;
    const bool open = BW::DevRead(p);
    const unsigned ignored = BW::DevIgnoredClicks() - g_ignored0;
    const bool banned = Banned(g_guestId);
    if (open && ignored > 0 && !banned) return Res::Done;
    if (g_pressEndMs - g_shownMs >= ::GetDoubleClickTime()) {
        Invalid("the second press ended after the double-click time, so it was no double click");
        return Res::Wait;
    }
    FinishF(RV::Outcome::Fail, "the double click's second press was not held: window open %d, clicks ignored %u, guest banned %d",
            open ? 1 : 0, ignored, banned ? 1 : 0);
    return Res::Wait;
}

Res AddressJudge() {
    BW::DevParts p;
    if (!BW::DevRead(p)) {
        Fail("the ban window is gone before its address check was read");
        return Res::Wait;
    }
    if (p.addressLive || p.addressLine != Wide(l10n::T(kUnknownAddress))) {
        FinishF(RV::Outcome::Fail, "with an unknown address the check is enabled %d and the line reads '%ls'",
                p.addressLive ? 1 : 0, p.addressLine.c_str());
        return Res::Wait;
    }
    ShotNow(L"pause-players-admin-window.png");
    return Res::Done;
}

Res EscapeWindow() {
    if (!g_sent) {
        g_keys0 = NK::ModalKeysSeen();
        if (!GW::PostKeyPress(VK_ESCAPE)) {
            Invalid("the game window was not found to post to");
            return Res::Wait;
        }
        g_sent = true;
        g_keyDrain = 0;
        return Res::Wait;
    }
    BW::DevParts p;
    if (!BW::DevRead(p)) {
        if (Banned(g_guestId)) {
            Fail("Escape on the ban window banned the guest");
            return Res::Wait;
        }
        g_sent = false;
        return Res::Done;
    }
    if (NK::ModalKeysSeen() == g_keys0) return Res::Wait;
    if (g_keyDrain == 0) g_keyDrain = GT::DrainSerial();
    if (GT::DrainSerial() <= g_keyDrain + 1) return Res::Wait;   // the key's hand-over runs in a later drain
    Fail("Escape did not close the ban window");
    return Res::Wait;
}

Res WaitClicks() {
    BW::DevParts p;
    if (!BW::DevRead(p)) {
        Fail("the Ban press did not open the ban window again");
        return Res::Wait;
    }
    return p.takesClicks ? Res::Done : Res::Wait;
}

// Back pressed twice as one double click. The first press closes the window; the second goes out at the same point as a raw
// message, past the wait the drill's own presses keep, so the window procedure is what must take it.
Res BackOnce() {
    BW::DevParts p;
    if (!Keeping()) {
        if (!BW::DevRead(p)) {
            Fail("the ban window is not open for the double click on Back");
            return Res::Wait;
        }
        g_tails0 = NK::ClosingTailsTaken();
        g_handled0 = Dev::PageButtonsHandled();
        g_reply0 = Dev::ReplyLine();
    }
    if (PressKept(p.backButton, "the window's Back button") == Res::Wait) return Res::Wait;
    if (BW::DevRead(p)) {
        Fail("the window's Back button did not close the window");
        return Res::Wait;
    }
    return Res::Done;
}

// The second press waits until Slate reads a page button under the still pointer: sooner it finds nothing there, and a
// press that finds nothing would pass with the taking off too.
Res BackAgain() {
    if (NK::MsSinceLeftPress() >= ::GetDoubleClickTime()) {
        Invalid("no pressable page button read hovered where Back stood within the double-click time");
        return Res::Wait;
    }
    std::vector<void*> buttons = {Dev::EveryoneButton(0), Dev::EveryoneButton(1)};
    for (int i = 0; i < kBandButtons; ++i) buttons.push_back(Dev::BandButton(i));
    int at = -1;
    for (size_t i = 0; i < buttons.size() && at < 0; ++i) {
        bool hovered = false;
        if (Shown(buttons[i]) && U::WidgetIsEnabled(buttons[i]).value_or(false) &&
            U::WidgetIsHovered(buttons[i], hovered) && hovered)
            at = static_cast<int>(i);
    }
    if (at < 0) return Res::Wait;
    UE_LOGI("pause_players_drill: admin: page button %d reads hovered where Back stood, %u ms after the first press", at,
            static_cast<unsigned>(NK::MsSinceLeftPress()));
    g_second = PC::Aim{};
    g_second.x = g_pressX;
    g_second.y = g_pressY;
    if (!GW::PostMouse(WM_LBUTTONDOWN, static_cast<int>(g_second.x), static_cast<int>(g_second.y),
                       ui::native_pointer::kInjected | MK_LBUTTON) ||
        !PC::PostUp(g_second)) {
        Invalid("the game window was not found to post to");
        return Res::Wait;
    }
    return Res::Done;
}

// Nothing under Back was pressed: no page button's handler ran, the guest is picked, here and not banned, and the reply
// line stands. The effect is judged first, then that the press was taken.
Res BackJudge() {
    if (!PC::ClickHandled(g_second)) return Res::Wait;
    BW::DevParts p;
    const bool open = BW::DevRead(p);
    const unsigned handled = Dev::PageButtonsHandled() - g_handled0;
    const uint32_t taken = NK::ClosingTailsTaken() - g_tails0;
    const M::Entry* const e = GuestRow();
    const bool banned = Banned(g_guestId);
    const bool picked = e && M::PickedNo() == e->playerNo;
    const std::wstring reply = Dev::ReplyLine();
    if (open || handled > 0 || !e || banned || !picked || reply != g_reply0) {
        FinishF(RV::Outcome::Fail,
                "the second press of the double click pressed what stood beneath: page button handlers run %u, window open "
                "%d, guest here %d, banned %d, picked %d, reply '%ls' (presses taken %u)",
                handled, open ? 1 : 0, e ? 1 : 0, banned ? 1 : 0, picked ? 1 : 0, reply.c_str(), taken);
        return Res::Wait;
    }
    if (taken != 1) {
        FinishF(RV::Outcome::Fail, "the second press of the double click on Back was not taken: presses taken %u", taken);
        return Res::Wait;
    }
    return Res::Done;
}

Res PressReason() {
    BW::DevParts p;
    BW::DevRead(p);
    return PressKept(p.reasonBox, "the reason field");
}

Res TypeReason() {
    BW::DevParts p;
    if (!BW::DevRead(p) || !p.reasonFocused) return Res::Wait;
    if (!g_sent) {
        g_sent = true;
        for (const char* c = kBanReason; *c; ++c)
            if (!GW::PostChar(static_cast<wchar_t>(*c))) {
                Invalid("the game window was not found to post to");
                return Res::Wait;
            }
        return Res::Wait;
    }
    if (p.reason != kBanReason) return Res::Wait;
    g_sent = false;
    return Res::Done;
}

Res PressWindowBan() {
    BW::DevParts p;
    BW::DevRead(p);
    if (PressKept(p.confirmButton, "the window's Ban button") == Res::Wait) return Res::Wait;
    if (BW::DevRead(p)) {
        Fail("the window's Ban button did not answer after the double-click time");
        return Res::Wait;
    }
    return Res::Done;
}

Res GuestWord() {
    std::string word;
    if (!Signal::Peek(kSigGuest, word)) return Res::Wait;
    if (word != "ok") {
        EndQuiet("the guest's end notice was wrong; it says the verdict once the ban is taken back");
        return Res::Wait;
    }
    return Res::Done;
}

Res ReplyJudge() {
    char said[256] = {};
    l10n::Fmt(said, sizeof(said), l10n::T(kYouBanned), g_guestNick.c_str());
    const std::wstring reply = Dev::ReplyLine();
    if (reply != Wide(said)) {
        FinishF(RV::Outcome::Fail, "after the ban the reply line reads '%ls'", reply.c_str());
        return Res::Wait;
    }
    return Res::Done;
}

Res PressBannedRow() {
    const int rank = Dev::RecordRank(g_guestId);
    if (rank < 0 && !Keeping()) {
        Fail("the banned guest is not in the Banned list");
        return Res::Wait;
    }
    return PressKept(Dev::RecordRow(rank), "the guest's Banned row");
}

Res BannedReason() {
    Dev::RecordPanel p;
    if (!Dev::ReadRecordPanel(p) || p.reason != Wide(kBanReason)) {
        FinishF(RV::Outcome::Fail, "the banned guest's panel reads reason '%ls'", p.reason.c_str());
        return Res::Wait;
    }
    return Res::Done;
}

Res PressSeenRow() { return PressKept(Dev::RecordRow(Dev::RecordRank(g_guestId)), "the guest's Seen before row"); }

Res SeenJudge() {
    const bool marked = Dev::RecordMarkedBanned(Dev::RecordRank(g_guestId));
    const bool ban = Dev::RecordBanButton() != nullptr;
    if (!marked || ban) {
        FinishF(RV::Outcome::Fail, "the banned guest in Seen before is marked Banned %d and has a Ban button %d",
                marked ? 1 : 0, ban ? 1 : 0);
        return Res::Wait;
    }
    return Res::Done;
}

Res AdminUnbanned() {
    const std::wstring reply = Dev::ReplyLine();
    const bool banned = Banned(g_guestId);
    if (banned && reply.empty()) return Res::Wait;   // the command has not run
    const bool row = Dev::RecordRank(g_guestId) >= 0;
    const bool drawn = Dev::RecordRowDraws(Wide(g_guestNick.c_str()));
    if (banned || row || drawn) {
        FinishF(RV::Outcome::Fail, "after Unban the guest is banned %d, listed %d, drawn on a row %d; the reply reads '%ls'",
                banned ? 1 : 0, row ? 1 : 0, drawn ? 1 : 0, reply.c_str());
        return Res::Wait;
    }
    Finish(RV::Outcome::Pass, "the ban window held its early click, a double click on Back pressed nothing beneath, the "
                              "typed reason reached the guest's end notice, the lists showed it and Unban took it out");
    return Res::Wait;
}

const Step kAdminHost[] = {
    {"the world, its player, the pause menu and the page's watches", &Ready, kReadyBoundMs},
    {"the shared folder", &AdminBegin, kBoundMs},
    {"the guest's line that its page is measured", &WaitSeen, kPeerBoundMs, kGuestReady, true},
    {"the player's Escape event", &Escape, kBoundMs},
    {"the pause menu to open with the Players button injected", &WaitMenu, kBoundMs},
    PP_OPENPAGE,
    {"the guest's row", &WaitGuestRow, kBoundMs},
    {"the buttons for everyone to be enabled", &EveryoneEnabled, kBoundMs},
    {"Bring everyone here to take a press", &PressBringAll, kBoundMs},
    {"Restore everyone's vitals to take a press", &PressRestoreAll, kBoundMs},
    {"the guest's line that both orders arrived", &WaitSeen, kPeerBoundMs, kGuestGot},
    {"the guest's card to take a press", &PickGuest, kBoundMs},
    {"the picture of the page with the guest picked", &ShotPage, kBoundMs},
    {"the Ban button to take a press", &PressBandBan, kBoundMs},
    {"the window's Ban button to take the second press", &SecondPress, kBoundMs},
    {"the second press to be judged", &EarlyJudge, kBoundMs},
    {"the address check to be read", &AddressJudge, kBoundMs},
    {"Escape to close the window", &EscapeWindow, kBoundMs},
    {"the Ban button to take a press again", &PressBandBan, kBoundMs},
    {"the window to take clicks again", &WaitClicks, kBoundMs},
    {"Back to take a press", &BackOnce, kBoundMs},
    {"a page button to stand where Back stood", &BackAgain, kBoundMs},
    {"its second press to be handled", &BackJudge, kBoundMs},
    {"the Ban button to take a second press", &PressBandBan, kBoundMs},
    {"the window to take clicks", &WaitClicks, kBoundMs},
    {"the reason field to take a press", &PressReason, kBoundMs},
    {"the typed reason", &TypeReason, kBoundMs},
    {"the picture of the typed reason", &ShotTyped, kBoundMs},
    {"the window's Ban button to take a press", &PressWindowBan, kBoundMs},
    {"the guest's word on its end notice", &GuestWord, kBoundMs},
    {"the reply line", &ReplyJudge, kBoundMs},
    {"the Banned tab to take a press", &PressBannedTab, kBoundMs},
    {"the guest's Banned row to take a press", &PressBannedRow, kBoundMs},
    {"the banned reason to be read", &BannedReason, kBoundMs},
    {"the Seen before tab to take a press", &PressSeenTab, kBoundMs},
    {"the guest's Seen before row to take a press", &PressSeenRow, kBoundMs},
    {"the Seen before row to be judged", &SeenJudge, kBoundMs},
    {"the Banned tab to take a second press", &PressBannedTab, kBoundMs},
    {"the guest's Banned row to take a second press", &PressBannedRow, kBoundMs},
    {"the Unban button to take a press", &PressUnban, kBoundMs},
    {"the unban's answer", &AdminUnbanned, kBoundMs},
};

template <size_t N>
Script Of(const Step (&steps)[N]) {
    return {steps, N};
}

}  // namespace

Script AdminScript(const std::string& arm, bool host) {
    if (arm == "admin") return host ? Of(kAdminHost) : Of(kAdminGuest);
    return {};
}

void ClearLeftBans() {
    std::vector<coop::ban_list::Entry> bans;
    coop::ban_list::GetSnapshot(bans);
    for (const coop::ban_list::Entry& b : bans)
        if (std::strcmp(b.reason, kTabsReason) == 0 || std::strcmp(b.reason, kBanReason) == 0) {
            UE_LOGI("pause_players_drill: a ban an earlier run left is removed");
            coop::ban_list::Remove(b.id, "");
        }
}

void AdminCleanup() {
    BW::DevDropReason(false);
    NK::DevStopTakingClosingTails(false);
    if (!g_host || (g_arm != "tabs" && g_arm != "admin")) return;
    coop::ban_list::Remove(kMadeUpId, "");
    if (!g_guestId.empty()) coop::ban_list::Remove(g_guestId.c_str(), "");
    if (g_signal) Signal::Mark(kSigCleaned);
}

}  // namespace coop::dev::pause_players_drill::detail
