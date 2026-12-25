// coop/dev/buildmark_drill.cpp -- the two lines, the host's send and the client's page. See coop/dev/buildmark_drill.h.

#include "coop/dev/buildmark_drill.h"

#include "buildmark_drill_detail.h"  // co-located private header (src tree, not include/)
#include "mod_settings_drill_detail.h"  // the player's Escape, which opens the pause menu

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_cursor.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/roster.h"
#include "coop/player/roster_ledger.h"
#include "coop/player/slot_count.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/text/utf8_codec.h"
#include "harness/screenshot.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/native_pointer.h"
#include "ui/pause_menu_state.h"
#include "ui/pause_players/pause_players_dev.h"
#include "ui/pause_players/pause_players_model.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <cstdint>
#include <string>

namespace coop::dev::buildmark_drill {
namespace detail {

Press Step(Pointer& p, void* widget, const char* what, const char*& why) {
    namespace PC = coop::dev::posted_click;
    if (!widget) return Press::Busy;
    switch (p.phase) {
    case 0:
        switch (PC::AimAtWidget(p.aim, widget)) {
        case PC::Aimed::Wait: return Press::Busy;
        case PC::Aimed::NoWindow: why = "the game window was not found to post to"; return Press::Failed;
        case PC::Aimed::Covered: why = PC::kCoveredText; return Press::Failed;
        case PC::Aimed::On: p.phase = 1; return Press::Busy;
        }
        return Press::Busy;
    case 1:
        switch (PC::PostDown(p.aim, widget)) {
        case PC::Pressed::Sent: p.phase = 2; return Press::Busy;
        case PC::Pressed::Moved: p.phase = 0; return Press::Busy;
        case PC::Pressed::NoWindow: why = "the game window was not found to post to"; return Press::Failed;
        }
        return Press::Busy;
    case 2:
        switch (PC::AwaitPress(p.aim, widget, what)) {
        case PC::Landing::Wait: return Press::Busy;
        case PC::Landing::Lost: p.phase = 0; return Press::Busy;
        case PC::Landing::GaveUp: why = PC::kNeverPressedText; return Press::Failed;
        case PC::Landing::Landed: break;
        }
        if (!PC::PostUp(p.aim)) {
            why = "the game window was not found to post to";
            return Press::Failed;
        }
        p.phase = 3;
        return Press::Busy;
    default:
        if (!PC::ClickHandled(p.aim)) return Press::Busy;
        p.phase = 0;
        if (const char* lost = PC::LostClick(false)) {
            why = lost;
            return Press::Failed;
        }
        PC::Forget(p.aim);
        return Press::Done;
    }
}

bool ReadText(void* widget, std::string& out) {
    std::wstring wide;
    if (!widget || !ui::mod_settings::calls::GetText(widget, L"TextBlock", L"GetText", wide)) return false;
    out = coop::text::ToUtf8(wide);
    return true;
}

}  // namespace detail

namespace {

namespace Dev = ui::pause_players::dev;
namespace M   = ui::pause_players::model;
namespace PS  = coop::dev::mod_settings_drill::detail::pause;
namespace RV  = coop::rig_verdict;
using Mark = coop::roster_ledger::BuildMark;

constexpr const char* kTag = "buildmark";
// Every step of the page is bounded, from the step's own start; a bound only says INVALID. The first one waits on a
// second process, which boots, hosts and takes this one in.
constexpr uint64_t kReadyBoundMs = 300000;
constexpr uint64_t kBoundMs = 90000;

enum class Arm { Off, List, Send, Page };

// The browser arm is buildmark_drill_browser.cpp's: off here.
Arm WhichArm() {
    static const Arm a = [] {
        const std::string s = coop::config::ResolveEnum(::coop::config_registry::rows::buildmark_drill);
        if (s == "list") return Arm::List;
        if (s == "send") return Arm::Send;
        if (s == "page") return Arm::Page;
        return Arm::Off;
    }();
    return a;
}

const char* MarkWord(Mark m) {
    return m == Mark::Signed ? "signed" : m == Mark::Unsigned ? "unsigned" : "unknown";
}

// ---- the two lines ----
std::string g_listSaid;
std::string g_pageSaid;

void ListLine(const coop::roster::Snapshot& snap) {
    if (!snap.inSession) {
        g_listSaid.clear();
        return;
    }
    std::string line;
    for (int i = 0; i < snap.count; ++i) {
        const coop::roster::Row& r = snap.rows[i];
        if (r.playerNo == coop::roster::kNoPlayerNo) continue;
        line += " " + std::to_string(r.playerNo) + "=" + MarkWord(r.buildMark);
    }
    if (line.empty() || line == g_listSaid) return;
    g_listSaid = line;
    UE_LOGI("buildmark: list%s", line.c_str());
}

void PageLine() {
    if (!Dev::PageShownNow()) {
        g_pageSaid.clear();
        return;
    }
    Dev::BuildRowView v;
    if (!Dev::BuildRowNow(v)) return;
    const std::string line = std::to_string(v.playerNo) + " mark=" + MarkWord(v.mark) + " row=\"" +
                             coop::text::ToUtf8(v.row) + "\" help=" + (v.help ? "1" : "0");
    if (line == g_pageSaid) return;
    g_pageSaid = line;
    UE_LOGI("buildmark: page %s", line.c_str());
}

// ---- the host's send ----
bool g_sent = false;

void SendTick(coop::net::Session& s) {
    if (g_sent || s.role() != coop::net::Role::Host) return;
    for (int slot = 1; slot < coop::players::kMaxPeers; ++slot) {
        if (!s.IsSlotWorldReady(slot)) continue;
        coop::net::BuildSignaturePayload p{};
        p.keyId = 1;  // a client refuses by its role, whatever the bytes say
        g_sent = s.SendReliableToSlot(slot, coop::net::ReliableKind::BuildSignature, &p, sizeof(p));
        if (g_sent) UE_LOGI("buildmark: sent a BuildSignature to slot %d", slot);
        return;
    }
}

// ---- the client's page ----
enum class At { WaitReady, Open, WaitMenu, PressPlayers, WaitPage, Pick, Read, Shot, Done };

const char* Waits(At at) {
    switch (at) {
    case At::WaitReady:    return "the join to be over, with the host's row and its own in the roster";
    case At::Open:         return "the pause menu to be asked for";
    case At::WaitMenu:     return "the pause menu with its Players button";
    case At::PressPlayers: return "the Players button to be pressed";
    case At::WaitPage:     return "the page to be shown";
    case At::Pick:         return "the player's card to be pressed";
    case At::Read:         return "the card's player to be the picked one";
    case At::Shot:         return "two frames of the page";
    case At::Done:         return "nothing";
    }
    return "?";
}

At       g_at = At::WaitReady;
uint64_t g_atMs = 0;              // when the current step began
unsigned g_enter0 = 0;            // the pause menu's enters before the drill asked for it
unsigned g_frames0 = 0;           // the page's frames at the read
unsigned short g_no[2] = {};      // the host's number, then this peer's own
int      g_card = 0;              // which of the two is being picked
detail::Pointer g_pointer;

void Go(At at) {
    g_at = at;
    g_atMs = ::GetTickCount64();
}

void Finish(RV::Outcome o, const char* what) {
    ui::native_pointer::Release();
    RV::Say(kTag, o, "%s", what);
    Go(At::Done);
}

bool Pressed(void* widget, const char* what) {
    const char* why = nullptr;
    const detail::Press r = detail::Step(g_pointer, widget, what, why);
    if (r == detail::Press::Failed) Finish(RV::Outcome::Invalid, why);
    return r == detail::Press::Done;
}

void ReadyStep(coop::net::Session& s, const coop::roster::Snapshot& snap) {
    if (s.role() != coop::net::Role::Client || !coop::net_pump::HasAnnouncedWorldReady() ||
        coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle || !Dev::WatchesLive())
        return;
    g_no[0] = g_no[1] = 0;
    for (int i = 0; i < snap.count; ++i) {
        if (snap.rows[i].isHost) g_no[0] = snap.rows[i].playerNo;
        if (snap.rows[i].isLocal) g_no[1] = snap.rows[i].playerNo;
    }
    if (g_no[0] == 0 || g_no[1] == 0) return;
    coop::dev::drill_cursor::EnsureInstalled();
    if (!coop::dev::drill_cursor::Installed()) {
        Finish(RV::Outcome::Invalid, "the drill cursor is not installed: run with drill_cursor=1");
        return;
    }
    g_enter0 = Dev::Seen().enter;
    Go(At::Open);
}

void PageTick(coop::net::Session& s, const coop::roster::Snapshot& snap) {
    if (g_at == At::Done) return;
    if (g_atMs == 0) g_atMs = ::GetTickCount64();
    if (::GetTickCount64() - g_atMs > (g_at == At::WaitReady ? kReadyBoundMs : kBoundMs)) {
        Finish(RV::Outcome::Invalid, (std::string("timed out waiting for ") + Waits(g_at)).c_str());
        return;
    }
    switch (g_at) {
    case At::WaitReady:
        ReadyStep(s, snap);
        return;
    case At::Open:
        if (!ui::pause_menu_state::IsPauseMenuOpen() && !PS::SendEscape()) {
            Finish(RV::Outcome::Invalid, "the Escape event was not found on the local player");
            return;
        }
        Go(At::WaitMenu);
        return;
    case At::WaitMenu:
        if (ui::pause_menu_state::IsPauseMenuOpen() && Dev::Seen().enter != g_enter0 && Dev::PlayersButton())
            Go(At::PressPlayers);
        return;
    case At::PressPlayers:
        if (Pressed(Dev::PlayersButton(), "the Players button")) Go(At::WaitPage);
        return;
    case At::WaitPage:
        if (Dev::PageShownNow()) Go(At::Pick);
        else Finish(RV::Outcome::Fail, "the page was not shown after the Players press");
        return;
    case At::Pick: {
        int rank = -1;
        if (!M::ByPlayerNo(g_no[g_card], &rank)) return;
        if (Pressed(Dev::CardButton(rank), "the player's card")) Go(At::Read);
        return;
    }
    case At::Read: {
        Dev::BuildRowView v;
        const bool read = Dev::BuildRowNow(v);
        if (v.playerNo != g_no[g_card]) {
            Finish(RV::Outcome::Fail, "a click on a player's card was handled and the player was not picked");
            return;
        }
        if (!read) {
            Finish(RV::Outcome::Invalid, "the picked player's Multivoid row could not be read");
            return;
        }
        g_frames0 = Dev::Seen().frames;
        Go(At::Shot);
        return;
    }
    case At::Shot: {
        if (Dev::Seen().frames < g_frames0 + 2) return;
        const wchar_t* const file = g_card == 0 ? L"buildmark-page-host.png" : L"buildmark-page-self.png";
        const bool ok = harness::screenshot::CaptureNamed(file);
        UE_LOGI("buildmark: shot coop-screenshots/%ls %s", file, ok ? "written" : "NOT written");
        if (++g_card < 2) {
            Go(At::Pick);
            return;
        }
        UE_LOGI("buildmark: page done");
        ui::native_pointer::Release();
        Go(At::Done);
        return;
    }
    case At::Done:
        return;
    }
}

}  // namespace

void OnFrameTail(coop::net::Session* session) {
    const Arm arm = WhichArm();
    if (arm == Arm::Off || !session) return;
    if (!session->running()) {
        g_listSaid.clear();
        g_pageSaid.clear();
        g_sent = false;
        return;
    }
    coop::roster::Snapshot snap;
    coop::roster::GetSnapshot(snap);
    ListLine(snap);
    if (arm == Arm::Send) SendTick(*session);
    if (arm == Arm::Page) PageTick(*session, snap);
    PageLine();
}

}  // namespace coop::dev::buildmark_drill
